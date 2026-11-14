#include "runtime/scene3d/Animation.h"

#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/PipelineState.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Shader.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceBinding.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceVariable.h>
#include <DiligentTools/ThirdParty/tinygltf/tiny_gltf.h>

#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentTools/AssetLoader/interface/GLTFLoader.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include "runtime/scene3d/Assets.h"

namespace cd::scene3d {
namespace {
using namespace Diligent;

float readFloat(const tinygltf::Model& model, int index, std::size_t element, unsigned component = 0) {
    const auto& accessor = model.accessors.at(index);
    const auto& view = model.bufferViews.at(accessor.bufferView);
    const auto& bytes = model.buffers.at(view.buffer).data;
    if (accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || element >= accessor.count ||
        component >= unsigned(tinygltf::GetNumComponentsInType(accessor.type))) {
        throw std::runtime_error("Invalid animation float accessor");
    }
    float result = 0;
    std::memcpy(&result,
                bytes.data() + view.byteOffset + accessor.byteOffset + element * accessor.ByteStride(view) +
                    component * sizeof(float),
                sizeof(float));
    return result;
}

struct Track {
    std::vector<float> times, values;
    unsigned width = 0;
    bool cubic = false, step = false;
    std::size_t key(float time) const;
    std::array<float, 8> sample(float time) const;
};

std::size_t Track::key(float time) const {
    const auto found = std::upper_bound(times.begin(), times.end(), time);
    return found == times.begin() ? 0 : std::size_t(found - times.begin() - 1);
}

std::array<float, 8> Track::sample(float time) const {
    std::array<float, 8> result{};
    if (times.empty()) {
        return result;
    }
    const auto first = key(time);
    const auto second = std::min(first + 1, times.size() - 1);
    const float duration = times[second] - times[first];
    const float u = duration > 0 ? std::clamp((time - times[first]) / duration, 0.0f, 1.0f) : 0;
    for (unsigned component = 0; component < width; ++component) {
        if (cubic) {
            const float p0 = values[(first * 3 + 1) * width + component];
            const float p1 = values[(second * 3 + 1) * width + component];
            const float tangent0 = values[(first * 3 + 2) * width + component] * duration;
            const float tangent1 = values[(second * 3) * width + component] * duration;
            result[component] = (2 * u * u * u - 3 * u * u + 1) * p0 + (u * u * u - 2 * u * u + u) * tangent0 +
                                (-2 * u * u * u + 3 * u * u) * p1 + (u * u * u - u * u) * tangent1;
        } else {
            const float p0 = values[first * width + component];
            const float p1 = values[second * width + component];
            result[component] = step ? p0 : p0 + u * (p1 - p0);
        }
    }
    return result;
}

constexpr char kMorphShader[] = R"hlsl(
cbuffer Constants { float4 weights[2]; uint startVertex; uint count; uint targetCount; uint tangentEnabled; };
StructuredBuffer<float4> original;
StructuredBuffer<float4> deltas;
RWByteAddressBuffer destination;
RWByteAddressBuffer tangents;
[numthreads(64, 1, 1)]
void main(uint3 group : SV_DispatchThreadID) {
    uint vertex = group.x;
    if (vertex >= count) return;
    float3 p = original[vertex * 3].xyz;
    float3 n = original[vertex * 3 + 1].xyz;
    float3 t = original[vertex * 3 + 2].xyz;
    for (uint target = 0; target < targetCount; ++target) {
        float weight = weights[target / 4][target % 4];
        uint offset = (target * count + vertex) * 3;
        p += deltas[offset].xyz * weight;
        n += deltas[offset + 1].xyz * weight;
        t += deltas[offset + 2].xyz * weight;
    }
    uint offset = (startVertex + vertex) * 32;
    destination.Store3(offset, asuint(p));
    if (dot(n, n) > 1e-12) n = normalize(n);
    destination.Store3(offset + 12, asuint(n));
    if (tangentEnabled != 0) {
        if (dot(t, t) > 1e-12) t = normalize(t);
        tangents.Store3((startVertex + vertex) * 12, asuint(t));
    }
}
)hlsl";

struct alignas(16) MorphConstants {
    std::array<float, 8> weights{};
    Uint32 start = 0, count = 0, targets = 0, tangent = 0;
};
}  // namespace

struct Animation::Impl {
    struct Record {
        int mesh = -1, primitive = -1;
        unsigned start = 0, count = 0, targets = 0;
        bool tangent = false;
        RefCntAutoPtr<IBuffer> original, deltas;
        RefCntAutoPtr<IShaderResourceBinding> binding;
    };

    explicit Impl(std::shared_ptr<const Assets> source);
    std::shared_ptr<const Assets> assets;
    std::vector<int> sourceToNative;
    std::vector<int> nativeToSource;
    std::vector<std::array<float, 8>> nodeWeights;
    std::vector<std::vector<Track>> tracks;
    std::vector<Record> records;
    std::map<std::array<int, 8>, unsigned> offsets;
    unsigned nextVertex = 0;
    RefCntAutoPtr<IPipelineState> pipeline;
    RefCntAutoPtr<IBuffer> constants, dummy;
    std::uint64_t bytes = 0;

    void primitive(const tinygltf::Model& source, const tinygltf::Primitive& primitive);
    void dispatch(IDeviceContext* context, GLTF::Model& model, const Record& record,
                  const std::array<float, 8>& weights);
};

Animation::Impl::Impl(std::shared_ptr<const Assets> source) : assets(std::move(source)) {
    const auto& model = assets->model();
    sourceToNative.resize(model.nodes.size(), -1);
    nativeToSource.resize(model.nodes.size(), -1);
    nodeWeights.resize(model.nodes.size());
    tracks.resize(model.animations.size());
    std::size_t totalBytes = 0;
    for (std::size_t clip = 0; clip < model.animations.size(); ++clip) {
        const auto& animation = model.animations[clip];
        tracks[clip].resize(animation.samplers.size());
        for (const auto& channel : animation.channels) {
            const auto& sampler = animation.samplers[channel.sampler];
            auto& track = tracks[clip][channel.sampler];
            const auto& input = model.accessors[sampler.input];
            const auto& output = model.accessors[sampler.output];
            unsigned expected = channel.target_path == "rotation" ? 4 : 3;
            if (channel.target_path == "weights") {
                const auto mesh = model.nodes[channel.target_node].mesh;
                if (mesh < 0 || model.meshes[mesh].primitives.empty() || output.type != TINYGLTF_TYPE_SCALAR) {
                    throw std::runtime_error("Invalid weight animation target or shape");
                }
                expected = unsigned(model.meshes[mesh].primitives[0].targets.size());
            } else if (output.type != (expected == 4 ? TINYGLTF_TYPE_VEC4 : TINYGLTF_TYPE_VEC3)) {
                throw std::runtime_error("Invalid TRS animation output shape");
            }
            if (!track.times.empty()) {
                if (track.width != expected) {
                    throw std::runtime_error("Animation sampler has incompatible channel widths");
                }
                continue;
            }
            track.width = tinygltf::GetNumComponentsInType(output.type);
            if (channel.target_path == "weights") {
                const auto mesh = model.nodes[channel.target_node].mesh;
                if (mesh < 0 || model.meshes[mesh].primitives.empty()) {
                    throw std::runtime_error("Weight animation targets a node without a mesh");
                }
                track.width = static_cast<unsigned>(model.meshes[mesh].primitives[0].targets.size());
            }
            track.cubic = sampler.interpolation == "CUBICSPLINE";
            track.step = sampler.interpolation == "STEP";
            if (!track.width || track.width > 8 || input.count == 0 ||
                (sampler.interpolation != "LINEAR" && sampler.interpolation != "STEP" && !track.cubic) ||
                output.count * tinygltf::GetNumComponentsInType(output.type) !=
                    input.count * track.width * (track.cubic ? 3 : 1)) {
                throw std::runtime_error("Invalid animation output shape or interpolation");
            }
            totalBytes += input.count * sizeof(float) +
                          output.count * tinygltf::GetNumComponentsInType(output.type) * sizeof(float);
            if (totalBytes > 16 * 1024 * 1024) {
                throw std::runtime_error("Animation tracks exceed the decoded track budget");
            }
            for (std::size_t key = 0; key < input.count; ++key) {
                const float time = readFloat(model, sampler.input, key);
                if (time < 0 || (!track.times.empty() && time <= track.times.back())) {
                    throw std::runtime_error("Animation key times are not strictly increasing");
                }
                track.times.push_back(time);
            }
            for (std::size_t key = 0; key < output.count; ++key) {
                for (int component = 0; component < tinygltf::GetNumComponentsInType(output.type); ++component) {
                    track.values.push_back(readFloat(model, sampler.output, key, component));
                }
            }
        }
    }
}

void Animation::Impl::primitive(const tinygltf::Model& source, const tinygltf::Primitive& primitive) {
    std::array<int, 8> key{};
    for (std::size_t index = 0; index < key.size(); ++index) {
        const auto found = primitive.attributes.find(GLTF::DefaultVertexAttributes[index].Name);
        key[index] = found == primitive.attributes.end() ? -1 : found->second;
    }
    auto found = offsets.find(key);
    const auto count = static_cast<unsigned>(source.accessors.at(primitive.attributes.at("POSITION")).count);
    if (found == offsets.end()) {
        found = offsets.emplace(key, nextVertex).first;
        nextVertex += count;
    }
    if (primitive.targets.empty()) {
        return;
    }
    for (std::size_t mesh = 0; mesh < source.meshes.size(); ++mesh) {
        for (std::size_t index = 0; index < source.meshes[mesh].primitives.size(); ++index) {
            if (&source.meshes[mesh].primitives[index] == &primitive) {
                Record record;
                record.mesh = static_cast<int>(mesh);
                record.primitive = static_cast<int>(index);
                record.start = found->second;
                record.count = count;
                record.targets = static_cast<unsigned>(primitive.targets.size());
                record.tangent = primitive.attributes.contains("TANGENT");
                records.push_back(std::move(record));
                return;
            }
        }
    }
}

Animation::Animation(std::shared_ptr<const Assets> assets) : impl_(std::make_unique<Impl>(std::move(assets))) {}

Animation::~Animation() = default;

void Animation::loaderCallbacks(GLTF::ModelCreateInfo& info) {
    info.NodeLoadCallback = [this](const void*, int source, const void*, GLTF::Node& destination) {
        impl_->sourceToNative.at(source) = destination.Index;
        impl_->nativeToSource.at(destination.Index) = source;
    };
    info.PrimitiveLoadCallback = [this](const void* model, const void* primitive, GLTF::Primitive&) {
        impl_->primitive(*static_cast<const tinygltf::Model*>(model),
                         *static_cast<const tinygltf::Primitive*>(primitive));
    };
}

void Animation::initialize(IRenderDevice* device, GLTF::Model& model) {
    using Interpolation = GLTF::AnimationSampler::INTERPOLATION_TYPE;
    for (std::size_t clip = 0; clip < model.Animations.size(); ++clip) {
        auto& animation = model.Animations[clip];
        std::vector<GLTF::AnimationChannel> channels;
        channels.reserve(animation.Channels.size());
        for (const auto& channel : animation.Channels) {
            if (channel.PathType != GLTF::AnimationChannel::PATH_TYPE::WEIGHTS) {
                channels.emplace_back(channel.PathType, channel.pNode, channel.SamplerIndex);
            }
        }
        animation.Channels.swap(channels);
        std::vector<GLTF::AnimationSampler> samplers;
        samplers.reserve(animation.Samplers.size());
        for (std::size_t index = 0; index < animation.Samplers.size(); ++index) {
            auto& original = animation.Samplers[index];
            const auto& track = impl_->tracks.at(clip).at(index);
            const bool adapt = original.Interpolation == Interpolation::CUBICSPLINE || original.Inputs.size() == 1;
            samplers.emplace_back(adapt ? Interpolation::STEP : original.Interpolation);
            samplers.back().Inputs = original.Inputs;
            samplers.back().OutputsVec4 = original.OutputsVec4;
            if (adapt && track.width > 1) {
                samplers.back().OutputsVec4.resize(original.Inputs.size());
            }
        }
        animation.Samplers.swap(samplers);
    }
    if (impl_->records.empty()) {
        return;
    }
    ShaderCreateInfo shader;
    shader.Desc.Name = "Scene3D bounded GPU morph";
    shader.Desc.ShaderType = SHADER_TYPE_COMPUTE;
    shader.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    shader.ShaderCompiler = SHADER_COMPILER_FXC;
    shader.HLSLVersion = {5, 0};
    shader.EntryPoint = "main";
    shader.Source = kMorphShader;
    RefCntAutoPtr<IShader> compute;
    device->CreateShader(shader, &compute);
    if (!compute) {
        throw std::runtime_error("Morph shader creation failed");
    }
    BufferDesc constants;
    constants.Name = "Scene3D morph constants";
    constants.Size = sizeof(MorphConstants);
    constants.BindFlags = BIND_UNIFORM_BUFFER;
    device->CreateBuffer(constants, nullptr, &impl_->constants);
    BufferDesc dummy;
    dummy.Name = "Scene3D unused tangent target";
    dummy.Size = 16;
    dummy.BindFlags = BIND_UNORDERED_ACCESS;
    dummy.Mode = BUFFER_MODE_RAW;
    device->CreateBuffer(dummy, nullptr, &impl_->dummy);
    ComputePipelineStateCreateInfo pipeline;
    pipeline.PSODesc.Name = "Scene3D morph application";
    pipeline.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;
    pipeline.PSODesc.ResourceLayout.DefaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
    pipeline.pCS = compute;
    device->CreateComputePipelineState(pipeline, &impl_->pipeline);
    if (!impl_->pipeline || !impl_->constants || !impl_->dummy) {
        throw std::runtime_error("Morph pipeline allocation failed");
    }
    const auto& source = impl_->assets->model();
    auto structured = [device, this](const std::vector<float4>& data, const char* name) {
        BufferDesc description;
        description.Name = name;
        description.Size = data.size() * sizeof(float4);
        description.Mode = BUFFER_MODE_STRUCTURED;
        description.ElementByteStride = sizeof(float4);
        description.BindFlags = BIND_SHADER_RESOURCE;
        description.Usage = USAGE_IMMUTABLE;
        BufferData contents{data.data(), description.Size};
        RefCntAutoPtr<IBuffer> buffer;
        device->CreateBuffer(description, &contents, &buffer);
        if (!buffer) {
            throw std::runtime_error("Morph resource allocation failed");
        }
        impl_->bytes += description.Size;
        return buffer;
    };
    for (auto& record : impl_->records) {
        const auto& primitive = source.meshes[record.mesh].primitives[record.primitive];
        std::vector<float4> original(record.count * 3);
        std::vector<float4> deltas(record.count * record.targets * 3);
        const std::array<const char*, 3> attributes{"POSITION", "NORMAL", "TANGENT"};
        for (unsigned vertex = 0; vertex < record.count; ++vertex) {
            for (unsigned attribute = 0; attribute < attributes.size(); ++attribute) {
                const auto base = primitive.attributes.find(attributes[attribute]);
                if (base != primitive.attributes.end()) {
                    for (unsigned axis = 0; axis < 3; ++axis) {
                        original[vertex * 3 + attribute][axis] = readFloat(source, base->second, vertex, axis);
                    }
                }
                for (unsigned target = 0; target < record.targets; ++target) {
                    const auto delta = primitive.targets[target].find(attributes[attribute]);
                    if (delta != primitive.targets[target].end()) {
                        for (unsigned axis = 0; axis < 3; ++axis) {
                            deltas[(target * record.count + vertex) * 3 + attribute][axis] =
                                readFloat(source, delta->second, vertex, axis);
                        }
                    }
                }
            }
        }
        record.original = structured(original, "Scene3D morph base");
        record.deltas = structured(deltas, "Scene3D morph deltas");
        impl_->pipeline->CreateShaderResourceBinding(&record.binding, true);
        auto set = [&](const char* name, IDeviceObject* object) {
            auto* variable = record.binding->GetVariableByName(SHADER_TYPE_COMPUTE, name);
            if (!variable || !object) {
                throw std::runtime_error("Morph resource binding is unavailable");
            }
            variable->Set(object);
        };
        set("Constants", impl_->constants);
        set("original", record.original->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE));
        set("deltas", record.deltas->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE));
        set("destination", model.GetVertexBuffer(0)->GetDefaultView(BUFFER_VIEW_UNORDERED_ACCESS));
        auto* tangent = record.tangent ? model.GetVertexBuffer(4) : impl_->dummy.RawPtr();
        set("tangents", tangent->GetDefaultView(BUFFER_VIEW_UNORDERED_ACCESS));
    }
}

void Animation::compute(GLTF::Model& model, GLTF::ModelTransforms& transforms, const std::array<float, 16>& root,
                        unsigned scene, int clip, float time) {
    if (clip >= 0 && clip < int(impl_->tracks.size())) {
        const auto& source = impl_->assets->model();
        for (const auto& channel : source.animations[clip].channels) {
            const auto& track = impl_->tracks[clip][channel.sampler];
            if (channel.target_path != "weights" && (track.cubic || track.times.size() == 1)) {
                auto& sampler = model.Animations[clip].Samplers[channel.sampler];
                const auto values = track.sample(time);
                float4 output{values[0], values[1], values[2], values[3]};
                if (channel.target_path == "rotation") {
                    const float length = std::sqrt(dot(output, output));
                    if (length < 1e-6f) {
                        throw std::runtime_error("Degenerate cubic rotation quaternion");
                    }
                    output /= length;
                }
                sampler.OutputsVec4.at(track.key(time)) = output;
            }
        }
    }
    float4x4 matrix;
    static_assert(sizeof(matrix) == sizeof(root));
    std::memcpy(&matrix, root.data(), sizeof(matrix));
    model.ComputeTransforms(scene, transforms, matrix, clip, time);
    const auto& source = impl_->assets->model();
    for (std::size_t node = 0; node < source.nodes.size(); ++node) {
        auto& weights = impl_->nodeWeights[node];
        weights = {};
        const int mesh = source.nodes[node].mesh;
        if (mesh < 0) {
            continue;
        }
        const auto& defaults =
            source.nodes[node].weights.empty() ? source.meshes[mesh].weights : source.nodes[node].weights;
        for (std::size_t target = 0; target < std::min<std::size_t>(8, defaults.size()); ++target) {
            weights[target] = static_cast<float>(defaults[target]);
        }
    }
    if (clip >= 0 && clip < int(source.animations.size())) {
        for (const auto& channel : source.animations[clip].channels) {
            if (channel.target_path == "weights") {
                impl_->nodeWeights[channel.target_node] = impl_->tracks[clip][channel.sampler].sample(time);
            }
        }
    }
}

void Animation::Impl::dispatch(IDeviceContext* context, GLTF::Model& model, const Record& record,
                               const std::array<float, 8>& weights) {
    MorphConstants values;
    values.weights = weights;
    values.start = record.start + model.GetBaseVertex();
    values.count = record.count;
    values.targets = record.targets;
    values.tangent = record.tangent;
    context->UpdateBuffer(constants, 0, sizeof(values), &values, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    context->SetPipelineState(pipeline);
    context->CommitShaderResources(record.binding, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DispatchComputeAttribs dispatch;
    dispatch.ThreadGroupCountX = (record.count + 63) / 64;
    context->DispatchCompute(dispatch);
    const StateTransitionDesc barriers[] = {
        {model.GetVertexBuffer(0), RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_VERTEX_BUFFER,
         STATE_TRANSITION_FLAG_UPDATE_STATE},
        {record.tangent ? model.GetVertexBuffer(4) : dummy.RawPtr(), RESOURCE_STATE_UNKNOWN,
         record.tangent ? RESOURCE_STATE_VERTEX_BUFFER : RESOURCE_STATE_UNORDERED_ACCESS,
         STATE_TRANSITION_FLAG_UPDATE_STATE}};
    context->TransitionResourceStates(static_cast<Uint32>(std::size(barriers)), barriers);
}

void Animation::resetMorphs(IDeviceContext* context, GLTF::Model& model) {
    for (const auto& record : impl_->records) {
        impl_->dispatch(context, model, record, {});
    }
}

void Animation::morphNode(IDeviceContext* context, GLTF::Model& model, int node) {
    const int mesh = impl_->assets->model().nodes.at(node).mesh;
    for (const auto& record : impl_->records) {
        if (record.mesh == mesh) {
            impl_->dispatch(context, model, record, impl_->nodeWeights.at(node));
        }
    }
}

int Animation::nativeNode(int source) const {
    return impl_->sourceToNative.at(source);
}

int Animation::sourceNode(int native) const {
    return native >= 0 && native < int(impl_->nativeToSource.size()) ? impl_->nativeToSource[native] : -1;
}

bool Animation::hasMorph(int node) const {
    const int mesh = impl_->assets->model().nodes.at(node).mesh;
    return mesh >= 0 && std::any_of(impl_->records.begin(), impl_->records.end(), [mesh](const auto& record) {
               return record.mesh == mesh;
           });
}

float Animation::duration(int clip) const {
    float end = 0;
    if (clip >= 0 && clip < int(impl_->tracks.size())) {
        for (const auto& track : impl_->tracks[clip]) {
            if (!track.times.empty()) {
                end = std::max(end, track.times.back());
            }
        }
    }
    return end;
}

std::array<float, 3> Animation::position(int node, const tinygltf::Primitive& primitive, std::size_t vertex) const {
    const auto& model = impl_->assets->model();
    std::array<float, 3> output{};
    for (unsigned axis = 0; axis < output.size(); ++axis) {
        output[axis] = readFloat(model, primitive.attributes.at("POSITION"), vertex, axis);
        for (std::size_t target = 0; target < primitive.targets.size(); ++target) {
            const auto found = primitive.targets[target].find("POSITION");
            if (found != primitive.targets[target].end()) {
                output[axis] += impl_->nodeWeights.at(node)[target] * readFloat(model, found->second, vertex, axis);
            }
        }
    }
    return output;
}

std::uint64_t Animation::gpuBytes() const {
    return impl_->bytes;
}

}  // namespace cd::scene3d
