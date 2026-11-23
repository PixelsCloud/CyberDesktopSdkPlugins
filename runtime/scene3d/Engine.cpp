#include "runtime/scene3d/Engine.h"

// Upstream native texture interfaces require D3D declarations before parsing.
// clang-format off
#include <d3d11.h>
// clang-format on

#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceBinding.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceVariable.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/TextureView.h>
#include <DiligentCore/Graphics/GraphicsEngineD3D11/interface/TextureD3D11.h>
#include <DiligentTools/ThirdParty/tinygltf/tiny_gltf.h>
#include <DirectXCollision.h>
#include <DirectXMath.h>
#include <wrl/client.h>

#include <DiligentCore/Common/interface/BasicMath.hpp>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Graphics/GraphicsTools/interface/MapHelper.hpp>
#include <DiligentFX/PBR/interface/GLTF_PBR_Renderer.hpp>
#include <DiligentTools/AssetLoader/interface/GLTFLoader.hpp>
#include <DiligentTools/AssetLoader/interface/GLTFResourceManager.hpp>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "runtime/scene3d/Animation.h"
#include "runtime/scene3d/Assets.h"
#include "runtime/scene3d/AudioWaveRenderer.h"
#include "runtime/scene3d/Device.h"
#include "runtime/scene3d/FountainRenderer.h"
#include "runtime/scene3d/ImportDevice.h"
#include "runtime/scene3d/PipelineCache.h"
#if CD_HAS_PHYSICS3D
#include "runtime/scene3d/PhysicsWorld.h"
#endif

namespace Diligent::HLSL {
// These upstream .fxh files intentionally require declaration order.
// clang-format off
#include <DiligentFX/Shaders/Common/public/BasicStructures.fxh>
#include <DiligentFX/Shaders/PBR/public/PBR_Structures.fxh>
#include <DiligentFX/Shaders/PBR/private/RenderPBR_Structures.fxh>
// clang-format on
}  // namespace Diligent::HLSL

namespace cd::scene3d {
namespace {
using namespace Diligent;
using namespace DirectX;
using Microsoft::WRL::ComPtr;
constexpr unsigned kShadowEdge = 1024;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

float4x4 matrix(FXMMATRIX value) {
    XMFLOAT4X4 stored;
    XMStoreFloat4x4(&stored, value);
    float4x4 result;
    static_assert(sizeof(result) == sizeof(stored));
    std::memcpy(&result, &stored, sizeof(result));
    return result;
}

std::array<float, 16> values(const float4x4& value) {
    std::array<float, 16> output;
    static_assert(sizeof(output) == sizeof(value));
    std::memcpy(output.data(), &value, sizeof(value));
    return output;
}

HLSL::CameraAttribs camera(const float3& position, const float4x4& view, const float4x4& projection, unsigned width,
                           unsigned height) {
    HLSL::CameraAttribs output{};
    output.f4Position = float4{position, 1};
    output.f4ViewportSize = {float(width), float(height), 1.0f / width, 1.0f / height};
    output.fNearPlaneZ = 0.05f;
    output.fFarPlaneZ = 30;
    output.fHandness = 1;
    output.mView = view.Transpose();
    output.mProj = projection.Transpose();
    output.mViewProj = (view * projection).Transpose();
    output.mViewInv = view.Inverse().Transpose();
    output.mProjInv = projection.Inverse().Transpose();
    output.mViewProjInv = (view * projection).Inverse().Transpose();
    return output;
}

PBR_Renderer::CreateInfo::PSMainSourceInfo colorOutput(PBR_Renderer::PSO_FLAGS) {
    PBR_Renderer::CreateInfo::PSMainSourceInfo source;
    source.OutputStruct = "struct PSOutput { float4 Color : SV_Target0; };";
    source.Footer = R"hlsl(
    PSOutput output;
    float alpha = saturate(OutColor.a);
    float3 straight = alpha > 0 ? max(OutColor.rgb, 0) / alpha : 0;
    float3 encoded = lerp(12.92 * straight, 1.055 * pow(straight, 1.0 / 2.4) - 0.055,
                          step(0.0031308, straight));
    output.Color = float4(saturate(encoded) * alpha, alpha);
    return output;
)hlsl";
    return source;
}

PBR_Renderer::CreateInfo::PSMainSourceInfo depthOutput(PBR_Renderer::PSO_FLAGS) {
    PBR_Renderer::CreateInfo::PSMainSourceInfo source;
    source.OutputStruct = "struct PSOutput { float Depth : SV_Depth; };";
    source.Footer = "PSOutput output; output.Depth = min(VSOut.ClipPos.z + 0.0002, 1.0); return output;";
    return source;
}

unsigned indexAt(const tinygltf::Model& model, const tinygltf::Primitive& primitive, std::size_t index) {
    if (primitive.indices < 0) {
        return static_cast<unsigned>(index);
    }
    const auto& accessor = model.accessors.at(primitive.indices);
    const auto& view = model.bufferViews.at(accessor.bufferView);
    const auto& data = model.buffers.at(view.buffer).data;
    const auto* encoded = data.data() + view.byteOffset + accessor.byteOffset + index * accessor.ByteStride(view);
    switch (accessor.componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
            return *encoded;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            std::uint16_t value;
            std::memcpy(&value, encoded, sizeof(value));
            return value;
        }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            std::uint32_t value;
            std::memcpy(&value, encoded, sizeof(value));
            return value;
        }
        default:
            throw std::runtime_error("Invalid glTF index component type");
    }
}
}  // namespace

struct Engine::Impl {
    struct Entity {
        QString id;
        int source = -1, native = -1;
        bool visible = true, castsShadow = true;
    };

    struct Transparent {
        int node = -1;
        unsigned primitive = 0;
        float depth = 0;
    };

    unsigned width, height;
    std::uint64_t budget, charged = 0;
    std::shared_ptr<Assets> assets;
    std::unique_ptr<Device> device;
    std::unique_ptr<PipelineCache> cache;
    std::unique_ptr<FountainRenderer> fountain;
    std::unique_ptr<AudioWaveRenderer> waves;
    bool spaceCreature = false;
    std::unique_ptr<Animation> animation;
    std::unique_ptr<GLTF::Model> model;
    std::unique_ptr<GLTF_PBR_Renderer> pbr, shadowRenderer;
#if CD_HAS_PHYSICS3D
    std::unique_ptr<PhysicsWorld> physics;
#endif
    std::vector<Entity> entities;
    std::vector<int> nodeEntities;
    QJsonObject worldSnapshot;
    double snapshotTime = -1;
    bool snapshotActive = false;
    GLTF_PBR_Renderer::ModelResourceBindings bindings, shadowBindings;
    RefCntAutoPtr<ITexture> color, depth, resolved, shadow, environment;
    RefCntAutoPtr<IBuffer> frame, shadowFrame;
    ComPtr<ID3D11Texture2D> nativeOutput;
    GLTF::ModelTransforms transforms;
    float4x4 root, view, projection, lightView, lightProjection;
    std::vector<int> originalNodes;
    std::vector<Transparent> transparent;
    GLTF::Mesh scratchMesh;
    QJsonObject options;
    bool shadows = false, ibl = false, dragging = false, pickPending = false;
    double pointerX = 0, pointerY = 0, pickX = 0, pickY = 0;
    float yaw = 0.45f, pitch = 0.25f, distance = 4;
    int clip = -1, selected = -1;
    float3 hit{};

    Impl(unsigned w, unsigned h, std::uint32_t low, std::int32_t high, std::uint64_t gpuBudget, const QString& asset,
         const QString& cachePath, const QJsonObject& configuration);
    void createTargets();
    void createModel();
    void createRenderers(bool withShadows, bool withIbl);
    void createEnvironment();
    void configure(const QJsonObject& configuration);
    void fillFrame(IBuffer* buffer, GLTF_PBR_Renderer& renderer, const HLSL::CameraAttribs& camera, bool shadowPass);
    void restoreNodes();
    void drawModel(GLTF_PBR_Renderer& renderer, GLTF_PBR_Renderer::ModelResourceBindings& resources, bool shadowPass);
    void render(double seconds, double simulationSeconds);
    void captureWorld(double simulationSeconds, bool force = false);
    void worldCommand(const QJsonObject& command);
    bool physicsActive() const;
    void pick();
    float3 vertex(int sourceNode, const tinygltf::Primitive& primitive, std::size_t vertex) const;
};

Engine::Impl::Impl(unsigned w, unsigned h, std::uint32_t low, std::int32_t high, std::uint64_t gpuBudget,
                   const QString& asset, const QString& cachePath, const QJsonObject& configuration)
    : width(w), height(h), budget(gpuBudget) {
    require(w > 0 && h > 0 && w <= 2048 && h <= 2048, "Invalid Scene3D target dimensions");
    spaceCreature = asset == "builtin:space-creature";
    if (asset == "builtin:fountain" || asset == "builtin:audio-waves" || spaceCreature) {
        charged = std::uint64_t(w) * h * 36 + (8ull << 20);
        const auto effectReservation = asset != "builtin:fountain" ? uint64_t(w) * h * 12 + (1ull << 20) : 0;
        require(charged + effectReservation + (4ull << 20) <= budget,
                "Procedural scene exceeds its GPU reservation budget");
        device = std::make_unique<Device>(low, high, configuration.value("diagnostics").toBool());
        cache = std::make_unique<PipelineCache>(device->graphics(), cachePath);
        createTargets();
        if (asset == "builtin:fountain") {
            fountain = std::make_unique<FountainRenderer>(device->graphics(), device->context(), w, h);
            charged += fountain->gpuBytes();
        } else {
            waves = std::make_unique<AudioWaveRenderer>(device->graphics(), device->context(), w, h, spaceCreature);
            charged += waves->gpuBytes();
        }
        configure(configuration);
        return;
    }
    const auto world = configuration.value("world").toObject();
    assets = std::make_shared<Assets>(asset, std::max(w, h), false, &world);
    charged = std::uint64_t(w) * h * 36 + assets->statistics().estimatedGpuBytes + 32ull * 1024 * 1024;
    require(charged + 4ull * 1024 * 1024 <= budget, "Scene3D scene exceeds its GPU reservation budget");
    device = std::make_unique<Device>(low, high, configuration.value("diagnostics").toBool());
    cache = std::make_unique<PipelineCache>(device->graphics(), cachePath);
    animation = std::make_unique<Animation>(assets);
    createTargets();
    createModel();
    auto description = assets->world();
    const auto restored = configuration.value("worldState").toObject().isEmpty()
                              ? description.value("state").toObject().value("entities").toArray()
                              : configuration.value("worldState").toObject().value("entities").toArray();
    auto definitions = description.value("entities").toArray();
    const bool hasBodies = std::any_of(definitions.begin(), definitions.end(), [](const auto& value) {
        return !value.toObject().value("body").toObject().isEmpty();
    });
    if (hasBodies) {
#if CD_HAS_PHYSICS3D
        physics = std::make_unique<PhysicsWorld>(description);
#else
        throw std::runtime_error("This Scene3D worker was built without the optional Physics3D module");
#endif
    }
    for (const auto& value : restored) {
        auto command = value.toObject();
        command["type"] = "pose";
        worldCommand(command);
    }
#if CD_HAS_PHYSICS3D
    if (physics && !restored.isEmpty()) {
        physics->restore({{"entities", restored}});
    }
#endif
    configure(configuration);
}

void Engine::Impl::createTargets() {
    TextureDesc description;
    description.Name = "Scene3D MSAA color";
    description.Type = RESOURCE_DIM_TEX_2D;
    description.Width = width;
    description.Height = height;
    description.Format = TEX_FORMAT_BGRA8_UNORM;
    description.SampleCount = 4;
    description.BindFlags = BIND_RENDER_TARGET;
    device->graphics()->CreateTexture(description, nullptr, &color);
    description.Name = "Scene3D MSAA depth";
    description.Format = TEX_FORMAT_D32_FLOAT;
    description.BindFlags = BIND_DEPTH_STENCIL;
    device->graphics()->CreateTexture(description, nullptr, &depth);
    description.Name = "Scene3D premultiplied output";
    description.SampleCount = 1;
    description.Format = TEX_FORMAT_BGRA8_UNORM;
    description.BindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
    device->graphics()->CreateTexture(description, nullptr, &resolved);
    require(color && depth && resolved, "Scene3D output allocation failed");
    RefCntAutoPtr<ITextureD3D11> native(resolved, IID_TextureD3D11);
    require(native && SUCCEEDED(native->GetD3D11Texture()->QueryInterface(IID_PPV_ARGS(&nativeOutput))),
            "Scene3D native output interface unavailable");
}

void Engine::Impl::createModel() {
    GLTF::ModelCreateInfo info;
    info.FileName = assets->fileName().c_str();
    info.ComputeBoundingBoxes = true;
    info.ReadWholeFileCallback = [source = assets](const char* path, std::vector<unsigned char>& data,
                                                   std::string& error) {
        return source->read(path, data, error);
    };
    info.FileExistsCallback = [source = assets](const char* path) {
        return source->exists(path);
    };
    RefCntAutoPtr<IRenderDevice> importer;
    if (assets->statistics().morphTargets) {
        createMorphImportDevice(device->graphics(), &importer);
        info.VertBufferBindFlags[0] = BIND_VERTEX_BUFFER | BIND_UNORDERED_ACCESS;
        info.VertBufferBindFlags[4] = BIND_VERTEX_BUFFER | BIND_UNORDERED_ACCESS;
    }
    animation->loaderCallbacks(info);
    model = std::make_unique<GLTF::Model>(importer ? importer.RawPtr() : device->graphics(), device->context(), info);
    require(!model->Scenes.empty(), "The glTF model has no scene");
    model->PrepareGPUResources(device->graphics(), device->context());
    animation->initialize(device->graphics(), *model);
    const auto scene = static_cast<unsigned>(std::max(0, model->DefaultSceneId));
    require(scene < model->Scenes.size(), "The glTF default scene is unavailable");
    model->ComputeTransforms(scene, transforms);
    const auto bounds = model->ComputeBoundingBox(scene, transforms);
    const float3 extent = bounds.Max - bounds.Min;
    const float maximum = std::max({extent.x, extent.y, extent.z});
    require(std::isfinite(maximum) && maximum > 1e-6f, "The glTF scene has no finite geometric bounds");
    root = float4x4::Translation(-(bounds.Min + bounds.Max) * 0.5f) * float4x4::Scale(2.0f / maximum);
    for (const auto* node : model->Scenes[scene].LinearNodes) {
        originalNodes.push_back(node->Index);
    }
    transparent.reserve(4096);
    scratchMesh.Primitives.reserve(1);
    entities.reserve(32);
    nodeEntities.resize(assets->model().nodes.size(), -1);
    for (const auto& value : assets->world().value("entities").toArray()) {
        const auto object = value.toObject();
        const int source = object.value("node").toInt(-1);
        const int native = animation->nativeNode(source);
        require(source >= 0 && native >= 0, "Shared-scene entity root was not imported");
        entities.push_back({object.value("id").toString(), source, native, object.value("visible").toBool(true),
                            object.value("castsShadow").toBool(true)});
    }
    for (size_t index = 0; index < entities.size(); ++index) {
        std::vector<int> pending{entities[index].source};
        while (!pending.empty()) {
            const int node = pending.back();
            pending.pop_back();
            if (node != entities[index].source &&
                std::any_of(entities.begin(), entities.end(), [&](const auto& entity) {
                    return entity.source == node;
                })) {
                continue;
            }
            nodeEntities.at(node) = int(index);
            const auto& children = assets->model().nodes.at(node).children;
            pending.insert(pending.end(), children.begin(), children.end());
        }
    }
}

void Engine::Impl::createEnvironment() {
    constexpr unsigned edge = 64;
    std::array<std::vector<float4>, 6> pixels;
    std::array<TextureSubResData, 6> surfaces{};
    for (unsigned face = 0; face < pixels.size(); ++face) {
        pixels[face].resize(edge * edge);
        for (unsigned y = 0; y < edge; ++y) {
            for (unsigned x = 0; x < edge; ++x) {
                const float u = (2.0f * x + 1) / edge - 1;
                const float v = (2.0f * y + 1) / edge - 1;
                const std::array<float3, 6> directions{
                    {{1, -v, -u}, {-1, -v, u}, {u, 1, v}, {u, -1, -v}, {u, -v, 1}, {-u, -v, -1}}};
                const float3 direction = normalize(directions[face]);
                const float top = std::max(0.0f, direction.y);
                const float box = 8 * std::pow(std::max(0.0f, dot(direction, normalize(float3{0.6f, 0.7f, 0.4f}))), 64);
                const float rim =
                    4 * std::pow(std::max(0.0f, dot(direction, normalize(float3{-0.7f, 0.1f, -0.6f}))), 32);
                pixels[face][y * edge + x] = {0.08f + top * 0.25f + box + rim * 0.5f,
                                              0.1f + top * 0.35f + box * 0.95f + rim * 0.65f,
                                              0.14f + top * 0.45f + box * 0.85f + rim, 1};
            }
        }
        surfaces[face].pData = pixels[face].data();
        surfaces[face].Stride = edge * sizeof(float4);
    }
    TextureDesc description;
    description.Name = "Scene3D self-authored studio environment";
    description.Type = RESOURCE_DIM_TEX_CUBE;
    description.ArraySize = 6;
    description.Width = description.Height = edge;
    description.Format = TEX_FORMAT_RGBA32_FLOAT;
    description.BindFlags = BIND_SHADER_RESOURCE;
    description.Usage = USAGE_IMMUTABLE;
    TextureData data;
    data.pSubResources = surfaces.data();
    data.NumSubresources = static_cast<Uint32>(surfaces.size());
    device->graphics()->CreateTexture(description, &data, &environment);
    require(environment != nullptr, "Scene3D IBL source allocation failed");
    pbr->PrecomputeCubemaps(device->context(), environment->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
}

void Engine::Impl::createRenderers(bool withShadows, bool withIbl) {
    bindings.Clear();
    shadowBindings.Clear();
    shadowRenderer.reset();
    pbr.reset();
    environment.Release();
    shadow.Release();
    shadowFrame.Release();
    frame.Release();
    shadows = withShadows;
    ibl = withIbl;
    GLTF_PBR_Renderer::CreateInfo info;
    info.NumRenderTargets = 1;
    info.RTVFormats[0] = TEX_FORMAT_BGRA8_UNORM;
    info.DSVFormat = TEX_FORMAT_D32_FLOAT;
    info.FrontCounterClockwise = true;
    info.MaxJointCount = 128;
    info.MaxLightCount = 1;
    info.MaxShadowCastingLightCount = shadows ? 1 : 0;
    info.EnableShadows = shadows;
    info.EnableIBL = ibl;
    info.GetPSMainSource = colorOutput;
    pbr = std::make_unique<GLTF_PBR_Renderer>(device->graphics(), cache->get(), device->context(), info);
    BufferDesc description;
    description.Name = "Scene3D PBR frame";
    description.Size = pbr->GetPRBFrameAttribsSize();
    description.BindFlags = BIND_UNIFORM_BUFFER;
    description.Usage = USAGE_DYNAMIC;
    description.CPUAccessFlags = CPU_ACCESS_WRITE;
    device->graphics()->CreateBuffer(description, nullptr, &frame);
    require(frame != nullptr, "PBR frame allocation failed");
    if (ibl) {
        createEnvironment();
    }
    bindings = pbr->CreateResourceBindings(*model, frame);
    if (shadows) {
        TextureDesc texture;
        texture.Name = "Scene3D directional depth shadow";
        texture.Type = RESOURCE_DIM_TEX_2D_ARRAY;
        texture.ArraySize = 1;
        texture.Width = texture.Height = kShadowEdge;
        texture.Format = TEX_FORMAT_D32_FLOAT;
        texture.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
        device->graphics()->CreateTexture(texture, nullptr, &shadow);
        require(shadow != nullptr, "Scene3D shadow allocation failed");
        for (auto& binding : bindings.MaterialSRB) {
            auto* variable = binding->GetVariableByName(SHADER_TYPE_PIXEL, "g_ShadowMap");
            require(variable != nullptr, "PBR shadow map binding unavailable");
            variable->Set(shadow->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        }
        info.NumRenderTargets = 0;
        info.RTVFormats[0] = TEX_FORMAT_UNKNOWN;
        info.EnableShadows = false;
        info.EnableIBL = false;
        info.EnableAO = false;
        info.EnableEmissive = false;
        info.MaxLightCount = 0;
        info.MaxShadowCastingLightCount = 0;
        info.GetPSMainSource = depthOutput;
        shadowRenderer = std::make_unique<GLTF_PBR_Renderer>(device->graphics(), cache->get(), device->context(), info);
        description.Name = "Scene3D shadow camera";
        description.Size = shadowRenderer->GetPRBFrameAttribsSize();
        device->graphics()->CreateBuffer(description, nullptr, &shadowFrame);
        require(shadowFrame != nullptr, "Shadow frame allocation failed");
        shadowBindings = shadowRenderer->CreateResourceBindings(*model, shadowFrame);
    }
}

void Engine::Impl::configure(const QJsonObject& configuration) {
    const auto nextYaw = configuration.value("yaw").toDouble(0.45);
    const auto nextPitch = configuration.value("pitch").toDouble(0.25);
    const auto nextDistance = configuration.value("distance").toDouble(4);
    const auto metallic = configuration.value("metallic").toDouble(0.85);
    const auto roughness = configuration.value("roughness").toDouble(0.24);
    require(std::isfinite(nextYaw) && std::isfinite(nextPitch) && std::isfinite(nextDistance) &&
                std::abs(nextPitch) <= 1.45 && nextDistance >= 1.3 && nextDistance <= 20 && std::isfinite(metallic) &&
                metallic >= 0 && metallic <= 1 && std::isfinite(roughness) && roughness >= 0.04 && roughness <= 1,
            "Invalid Scene3D camera or material options");
    if (fountain || waves) {
        if (options.isEmpty() || configuration.value("yaw") != options.value("yaw")) {
            yaw = float(nextYaw);
        }
        if (options.isEmpty() || configuration.value("pitch") != options.value("pitch")) {
            pitch = float(nextPitch);
        }
        if (options.isEmpty() || configuration.value("distance") != options.value("distance")) {
            distance = float(nextDistance);
        }
        options = configuration;
        return;
    }
    if (!pbr || configuration.value("yaw") != options.value("yaw")) {
        yaw = static_cast<float>(nextYaw);
    }
    if (!pbr || configuration.value("pitch") != options.value("pitch")) {
        pitch = static_cast<float>(nextPitch);
    }
    if (!pbr || configuration.value("distance") != options.value("distance")) {
        distance = static_cast<float>(nextDistance);
    }
    const bool nextShadows = configuration.value("shadows").toBool(true);
    const bool nextIbl = configuration.value("ibl").toBool(true);
    if (!pbr || nextShadows != shadows || nextIbl != ibl) {
        createRenderers(nextShadows, nextIbl);
    }
    clip = model->Animations.empty() ? -1 : 0;
    const auto requested = configuration.value("animation").toString();
    if (requested.startsWith("clip:")) {
        bool valid = false;
        const auto index = requested.sliced(5).toUInt(&valid);
        require(valid && index < model->Animations.size(), "Unknown glTF animation index");
        clip = int(index);
    } else if (!requested.isEmpty()) {
        clip = -1;
        for (std::size_t index = 0; index < model->Animations.size(); ++index) {
            if (QString::fromStdString(model->Animations[index].Name) == requested) {
                clip = static_cast<int>(index);
                break;
            }
        }
        require(clip >= 0, "Unknown glTF animation clip");
    }
    if (assets->builtin() && !model->Materials.empty()) {
        const auto tint = configuration.value("color").toArray();
        if (tint.size() == 3 || tint.size() == 4) {
            for (const auto& component : tint) {
                require(component.isDouble() && std::isfinite(component.toDouble()) && component.toDouble() >= 0 &&
                            component.toDouble() <= 1,
                        "Invalid Scene3D tint");
            }
            const auto linear = [](double value) {
                return float(value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4));
            };
            const float alpha = tint.size() == 4 ? float(tint[3].toDouble()) : 1;
            model->Materials[0].Attribs.BaseColorFactor = {linear(tint[0].toDouble()), linear(tint[1].toDouble()),
                                                           linear(tint[2].toDouble()), alpha};
            model->Materials[0].Attribs.AlphaMode =
                alpha < 1 ? GLTF::Material::ALPHA_MODE_BLEND : GLTF::Material::ALPHA_MODE_OPAQUE;
        }
        model->Materials[0].Attribs.MetallicFactor = static_cast<float>(metallic);
        model->Materials[0].Attribs.RoughnessFactor = static_cast<float>(roughness);
    }
    options = configuration;
}

void Engine::Impl::fillFrame(IBuffer* buffer, GLTF_PBR_Renderer& renderer, const HLSL::CameraAttribs& current,
                             bool shadowPass) {
    MapHelper<HLSL::PBRFrameAttribs> data(device->context(), buffer, MAP_WRITE, MAP_FLAG_DISCARD);
    *data = {};
    data->Camera = current;
    data->PrevCamera = current;
    renderer.SetInternalShaderParameters(data->Renderer);
    data->Renderer.AverageLogLum = 0.3f;
    data->Renderer.MiddleGray = 0.18f;
    data->Renderer.WhitePoint = 4;
    data->Renderer.OcclusionStrength = 1;
    data->Renderer.EmissionScale = 1;
    data->Renderer.IBLScale = {1, 1, 1, 1};
    data->Renderer.PointSize = 1;
    data->Renderer.LightCount = shadowPass ? 0 : 1;
    if (!shadowPass) {
        GLTF::Light light;
        light.Type = GLTF::Light::TYPE::DIRECTIONAL;
        light.Intensity = 3;
        const float3 direction = normalize(float3{3, -6, -4});
        auto* lights = reinterpret_cast<HLSL::PBRLightAttribs*>(data + 1);
        GLTF_PBR_Renderer::WritePBRLightShaderAttribs({&light, nullptr, &direction, 1, shadows ? 0 : -1}, lights);
        if (shadows) {
            auto* shadowInfo = reinterpret_cast<HLSL::PBRShadowMapInfo*>(lights + 1);
            *shadowInfo = {};
            shadowInfo->WorldToLightProjSpace = (lightView * lightProjection).Transpose();
            shadowInfo->UVScale = {1, 1};
            shadowInfo->UVBias = {0, 0};
        }
    }
}

void Engine::Impl::restoreNodes() {
    auto& nodes = model->Scenes[std::max(0, model->DefaultSceneId)].LinearNodes;
    nodes.resize(originalNodes.size());
    for (std::size_t index = 0; index < originalNodes.size(); ++index) {
        nodes[index] = &model->Nodes[originalNodes[index]];
    }
}

void Engine::Impl::drawModel(GLTF_PBR_Renderer& renderer, GLTF_PBR_Renderer::ModelResourceBindings& materialBindings,
                             bool shadowPass) {
    const auto included = [&](int native) {
        const int source = animation->sourceNode(native);
        const int owner = source >= 0 && source < int(nodeEntities.size()) ? nodeEntities[source] : -1;
        return owner < 0 || (entities[owner].visible && (!shadowPass || entities[owner].castsShadow));
    };
    using RenderInfo = GLTF_PBR_Renderer::RenderInfo;
    RenderInfo info;
    info.SceneIndex = static_cast<unsigned>(std::max(0, model->DefaultSceneId));
    info.Flags = GLTF_PBR_Renderer::PSO_FLAG_DEFAULT | GLTF_PBR_Renderer::PSO_FLAG_ALL_TEXTURES |
                 GLTF_PBR_Renderer::PSO_FLAG_ENABLE_TEXCOORD_TRANSFORM;
    info.Flags &= ~GLTF_PBR_Renderer::PSO_FLAG_CONVERT_OUTPUT_TO_SRGB;
    if (!ibl || shadowPass) {
        info.Flags &= ~GLTF_PBR_Renderer::PSO_FLAG_USE_IBL;
    }
    if (shadows && !shadowPass) {
        info.Flags |= GLTF_PBR_Renderer::PSO_FLAG_ENABLE_SHADOWS;
    }
    if (shadowPass) {
        info.Flags &= ~GLTF_PBR_Renderer::PSO_FLAG_ENABLE_TONE_MAPPING;
    }
    auto& nodes = model->Scenes[info.SceneIndex].LinearNodes;
    restoreNodes();
    animation->resetMorphs(device->context(), *model);
    std::size_t count = 0;
    transparent.clear();
    for (const int index : originalNodes) {
        const auto& node = model->Nodes[index];
        if (!node.pMesh || !included(index)) {
            continue;
        }
        const int source = animation->sourceNode(index);
        if (source >= 0 && animation->hasMorph(source)) {
            continue;
        }
        nodes[count++] = &model->Nodes[index];
    }
    nodes.resize(count);
    renderer.Begin(device->context());
    info.AlphaModes = RenderInfo::ALPHA_MODE_FLAG_OPAQUE | RenderInfo::ALPHA_MODE_FLAG_MASK;
    renderer.Render(device->context(), *model, transforms, nullptr, info, &materialBindings);
    for (const int index : originalNodes) {
        const int source = animation->sourceNode(index);
        if (source < 0 || !included(index) || !animation->hasMorph(source)) {
            continue;
        }
        animation->morphNode(device->context(), *model, source);
        nodes.resize(1);
        nodes[0] = &model->Nodes[index];
        renderer.Render(device->context(), *model, transforms, nullptr, info, &materialBindings);
    }
    if (!shadowPass) {
        for (const int index : originalNodes) {
            const auto& node = model->Nodes[index];
            if (!node.pMesh || !included(index)) {
                continue;
            }
            for (unsigned primitive = 0; primitive < node.pMesh->Primitives.size(); ++primitive) {
                const auto& mesh = node.pMesh->Primitives[primitive];
                if (model->Materials[mesh.MaterialId].Attribs.AlphaMode == GLTF::Material::ALPHA_MODE_BLEND) {
                    const auto center = (mesh.BB.Min + mesh.BB.Max) * 0.5f;
                    const auto viewed = float4(center, 1) * transforms.NodeGlobalMatrices[index] * view;
                    require(transparent.size() < 4096, "Transparent primitive budget exceeded");
                    transparent.push_back({index, primitive, -viewed.z});
                }
            }
        }
        std::sort(transparent.begin(), transparent.end(), [](const auto& first, const auto& second) {
            if (first.depth != second.depth) {
                return first.depth > second.depth;
            }
            return std::pair(first.node, first.primitive) < std::pair(second.node, second.primitive);
        });
        info.AlphaModes = RenderInfo::ALPHA_MODE_FLAG_BLEND;
        for (const auto& item : transparent) {
            const auto& original = model->Nodes[item.node];
            const int source = animation->sourceNode(item.node);
            if (source >= 0 && animation->hasMorph(source)) {
                animation->morphNode(device->context(), *model, source);
            }
            scratchMesh.Primitives.clear();
            const auto& primitive = original.pMesh->Primitives[item.primitive];
            scratchMesh.Primitives.emplace_back(primitive.FirstIndex, primitive.IndexCount, primitive.VertexCount,
                                                primitive.MaterialId, primitive.BB.Min, primitive.BB.Max);
            GLTF::Node local(original.Index);
            local.pMesh = &scratchMesh;
            local.SkinTransformsIndex = original.SkinTransformsIndex;
            local.pSkin = original.pSkin;
            nodes.resize(1);
            nodes[0] = &local;
            renderer.Render(device->context(), *model, transforms, nullptr, info, &materialBindings);
        }
    }
    restoreNodes();
}

bool Engine::Impl::physicsActive() const {
#if CD_HAS_PHYSICS3D
    return physics && physics->active();
#else
    return false;
#endif
}

void Engine::Impl::captureWorld(double simulationSeconds, bool force) {
    if (entities.empty() ||
        (!force && snapshotTime >= 0 && simulationSeconds < snapshotTime + .1 && snapshotActive == physicsActive())) {
        return;
    }
    QJsonArray snapshots;
    QJsonObject physical;
#if CD_HAS_PHYSICS3D
    if (physics) {
        physical = physics->snapshot();
    }
#endif
    const auto bodies = physical.value("bodies").toArray();
    for (const auto& entity : entities) {
        const auto& node = model->Nodes.at(entity.native);
        auto state = QJsonObject{
            {"id", entity.id},
            {"node", entity.source},
            {"position", QJsonArray{node.Translation.x, node.Translation.y, node.Translation.z}},
            {"rotation", QJsonArray{node.Rotation.q.x, node.Rotation.q.y, node.Rotation.q.z, node.Rotation.q.w}},
            {"scale", QJsonArray{node.Scale.x, node.Scale.y, node.Scale.z}},
            {"active", false},
            {"velocity", QJsonArray{0, 0, 0}},
            {"angularVelocity", QJsonArray{0, 0, 0}}};
        for (const auto& value : bodies) {
            const auto body = value.toObject();
            if (body.value("id") == entity.id) {
                state["position"] = body.value("position");
                state["rotation"] = body.value("rotation");
                state["velocity"] = body.value("velocity");
                state["angularVelocity"] = body.value("angularVelocity");
                state["active"] = body.value("active");
                break;
            }
        }
        snapshots.append(state);
    }
    physical.remove("bodies");
    worldSnapshot = {{"version", 1}, {"entities", snapshots}, {"physics", physical}};
    snapshotTime = simulationSeconds;
    snapshotActive = physicsActive();
}

void Engine::Impl::worldCommand(const QJsonObject& command) {
    if (waves) {
        waves->command(command);
        return;
    }
    if (fountain) {
        fountain->command(command);
        return;
    }
    if (command.value("type") == "reset") {
        for (const auto& value : assets->world().value("entities").toArray()) {
            auto pose = value.toObject();
            pose["type"] = "pose";
            if (!pose.contains("position")) {
                pose["position"] = QJsonArray{0, 0, 0};
            }
            if (!pose.contains("rotation")) {
                pose["rotation"] = QJsonArray{0, 0, 0, 1};
            }
            if (!pose.contains("scale")) {
                pose["scale"] = QJsonArray{1, 1, 1};
            }
            worldCommand(pose);
        }
#if CD_HAS_PHYSICS3D
        if (physics) {
            physics->command(command);
        }
#endif
        snapshotTime = -1;
        return;
    }
    const auto id = command.value("id").toString();
    const auto found = std::find_if(entities.begin(), entities.end(), [&](const auto& entity) {
        return entity.id == id;
    });
    const auto type = command.value("type").toString();
    if (type == "pose" && found != entities.end()) {
        const auto position = command.value("position").toArray();
        const auto rotation = command.value("rotation").toArray();
        require(position.size() == 3 && rotation.size() == 4, "Shared-scene pose needs a position and quaternion");
        float3 translation;
        float4 quaternion;
        for (int index = 0; index < 3; ++index) {
            const auto value = position[index].toDouble(std::numeric_limits<double>::quiet_NaN());
            require(std::isfinite(value) && std::abs(value) <= 1000, "Invalid shared-scene position");
            translation[index] = float(value);
        }
        for (int index = 0; index < 4; ++index) {
            const auto value = rotation[index].toDouble(std::numeric_limits<double>::quiet_NaN());
            require(std::isfinite(value), "Invalid shared-scene quaternion");
            quaternion[index] = float(value);
        }
        require(std::abs(dot(quaternion, quaternion) - 1) < .001, "Shared-scene quaternion is not normalized");
        auto& node = model->Nodes.at(found->native);
        const auto scale = command.value("scale").toArray();
        if (!scale.isEmpty()) {
            require(scale.size() == 3, "Shared-scene scale needs three components");
            float3 value;
            for (int axis = 0; axis < 3; ++axis) {
                const double component = scale[axis].toDouble();
                require(std::isfinite(component) && component >= .001 && component <= 100,
                        "Invalid shared-scene scale");
                value[axis] = float(component);
            }
#if CD_HAS_PHYSICS3D
            const bool rigid =
                physics && std::any_of(physics->poses().begin(), physics->poses().end(), [&](const auto& pose) {
                    return pose.node == found->source;
                });
            require(!rigid || (std::abs(node.Scale.x - value.x) < .001f && std::abs(node.Scale.y - value.y) < .001f &&
                               std::abs(node.Scale.z - value.z) < .001f),
                    "Physics3D collision sizes are immutable; reconfigure the scene to change scale");
#endif
            node.Scale = value;
        }
        node.Translation = translation;
        node.Rotation = QuaternionF(quaternion);
#if CD_HAS_PHYSICS3D
        if (physics) {
            const auto& poses = physics->poses();
            if (std::any_of(poses.begin(), poses.end(), [&](const auto& pose) {
                    return pose.node == found->source;
                })) {
                physics->command(command);
            }
        }
#endif
    } else {
#if CD_HAS_PHYSICS3D
        require(bool(physics), "This shared scene has no Physics3D bodies");
        physics->command(command);
#else
        throw std::runtime_error("Physics3D is not enabled in this worker");
#endif
    }
    snapshotTime = -1;
}

void Engine::Impl::render(double seconds, double simulationSeconds) {
    if (fountain || waves) {
        if (fountain) {
            fountain->render(color->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET),
                             depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL), seconds, simulationSeconds, yaw, pitch,
                             distance);
        } else {
            waves->render(color->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET),
                          depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL), seconds, simulationSeconds, yaw, pitch,
                          distance);
        }
        device->context()->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
        ResolveTextureSubresourceAttribs resolve;
        resolve.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
        resolve.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
        device->context()->ResolveTextureSubresource(color, resolved, resolve);
        pickPending = false;
        device->validate();
        return;
    }
    restoreNodes();
#if CD_HAS_PHYSICS3D
    if (physics) {
        if (!options.value("paused").toBool()) {
            physics->advance(simulationSeconds);
        }
        for (const auto& pose : physics->renderPoses()) {
            const int native = animation->nativeNode(pose.node);
            require(native >= 0, "Physics3D body lost its render node");
            auto& node = model->Nodes.at(native);
            node.Translation = {pose.position[0], pose.position[1], pose.position[2]};
            node.Rotation = QuaternionF{pose.rotation[0], pose.rotation[1], pose.rotation[2], pose.rotation[3]};
        }
    }
#endif
    const float duration = animation->duration(clip);
    const float time = duration > 0 ? static_cast<float>(std::fmod(std::max(0.0, seconds), duration)) : 0;
    animation->compute(*model, transforms, values(root), static_cast<unsigned>(std::max(0, model->DefaultSceneId)),
                       clip, time);
    const float fittedDistance = distance / std::min(1.0f, float(width) / height);
    const float3 eye{std::sin(yaw) * std::cos(pitch) * fittedDistance, std::sin(pitch) * fittedDistance,
                     std::cos(yaw) * std::cos(pitch) * fittedDistance};
    view = matrix(XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0)));
    projection =
        matrix(XMMatrixPerspectiveFovRH(XM_PI / 3, float(width) / height, 0.05f, std::max(30.0f, fittedDistance + 10)));
    lightView = matrix(XMMatrixLookAtRH(XMVectorSet(-3, 6, 4, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0)));
    lightProjection = matrix(XMMatrixOrthographicRH(4, 4, 0.05f, 30));
    if (shadows) {
        auto* target = shadow->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
        device->context()->SetRenderTargets(0, nullptr, target, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        device->context()->ClearDepthStencil(target, CLEAR_DEPTH_FLAG, 1, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        const Viewport viewport{Uint32(kShadowEdge), Uint32(kShadowEdge)};
        device->context()->SetViewports(1, &viewport, kShadowEdge, kShadowEdge);
        fillFrame(shadowFrame, *shadowRenderer,
                  camera({-3, 6, 4}, lightView, lightProjection, kShadowEdge, kShadowEdge), true);
        drawModel(*shadowRenderer, shadowBindings, true);
    }
    auto* target = color->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    auto* depthTarget = depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
    device->context()->SetRenderTargets(1, &target, depthTarget, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const float clear[4]{};
    device->context()->ClearRenderTarget(target, clear, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    device->context()->ClearDepthStencil(depthTarget, CLEAR_DEPTH_FLAG, 1, 0,
                                         RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const Viewport viewport{Uint32(width), Uint32(height)};
    device->context()->SetViewports(1, &viewport, width, height);
    fillFrame(frame, *pbr, camera(eye, view, projection, width, height), false);
    drawModel(*pbr, bindings, false);
    device->context()->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
    ResolveTextureSubresourceAttribs resolve;
    resolve.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    resolve.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    device->context()->ResolveTextureSubresource(color, resolved, resolve);
    if (pickPending) {
        pick();
        pickPending = false;
    }
    device->validate();
    captureWorld(simulationSeconds);
}

float3 Engine::Impl::vertex(int sourceNode, const tinygltf::Primitive& primitive, std::size_t vertexIndex) const {
    const auto position = animation->position(sourceNode, primitive, vertexIndex);
    float4 value{position[0], position[1], position[2], 1};
    const int native = animation->nativeNode(sourceNode);
    const auto& node = model->Nodes.at(native);
    const auto& source = assets->model();
    const auto joints = primitive.attributes.find("JOINTS_0");
    const auto weights = primitive.attributes.find("WEIGHTS_0");
    if (node.pSkin && joints != primitive.attributes.end() && weights != primitive.attributes.end()) {
        const auto& jointAccessor = source.accessors.at(joints->second);
        const auto& weightAccessor = source.accessors.at(weights->second);
        const auto& jointView = source.bufferViews.at(jointAccessor.bufferView);
        const auto& weightView = source.bufferViews.at(weightAccessor.bufferView);
        const auto* joint = source.buffers.at(jointView.buffer).data.data() + jointView.byteOffset +
                            jointAccessor.byteOffset + vertexIndex * jointAccessor.ByteStride(jointView);
        const auto* weight = source.buffers.at(weightView.buffer).data.data() + weightView.byteOffset +
                             weightAccessor.byteOffset + vertexIndex * weightAccessor.ByteStride(weightView);
        float4 blended{};
        for (unsigned component = 0; component < 4; ++component) {
            unsigned index = joint[component];
            if (jointAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                std::uint16_t encoded = 0;
                std::memcpy(&encoded, joint + component * 2, 2);
                index = encoded;
            }
            float influence = 0;
            if (weightAccessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
                std::memcpy(&influence, weight + component * 4, 4);
            } else if (weightAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                std::uint16_t encoded = 0;
                std::memcpy(&encoded, weight + component * 2, 2);
                influence = encoded / 65535.0f;
            } else {
                influence = weight[component] / 255.0f;
            }
            const auto& skin = transforms.Skins.at(node.SkinTransformsIndex);
            require(index < skin.JointMatrices.size(), "Skin joint index exceeds the scene skin");
            blended += (value * skin.JointMatrices[index]) * influence;
        }
        value = blended;
    }
    value = value * transforms.NodeGlobalMatrices.at(native);
    return {value.x, value.y, value.z};
}

void Engine::Impl::pick() {
    selected = -1;
    const auto inverse = (view * projection).Inverse();
    auto nearPoint = float4(float(pickX * 2 - 1), float(1 - pickY * 2), 0, 1) * inverse;
    auto farPoint = float4(float(pickX * 2 - 1), float(1 - pickY * 2), 1, 1) * inverse;
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;
    const auto origin = XMVectorSet(nearPoint.x, nearPoint.y, nearPoint.z, 1);
    const auto direction = XMVector3Normalize(
        XMVectorSet(farPoint.x - nearPoint.x, farPoint.y - nearPoint.y, farPoint.z - nearPoint.z, 0));
    float closest = std::numeric_limits<float>::max();
    const auto& source = assets->model();
    for (std::size_t node = 0; node < source.nodes.size(); ++node) {
        const int owner = nodeEntities.at(node);
        if (owner >= 0 && !entities[owner].visible) {
            continue;
        }
        const int mesh = source.nodes[node].mesh;
        if (mesh < 0 || animation->nativeNode(static_cast<int>(node)) < 0) {
            continue;
        }
        for (const auto& primitive : source.meshes[mesh].primitives) {
            const auto count = primitive.indices < 0 ? source.accessors.at(primitive.attributes.at("POSITION")).count
                                                     : source.accessors.at(primitive.indices).count;
            for (std::size_t index = 0; index + 2 < count; index += 3) {
                std::array<XMVECTOR, 3> triangle;
                for (unsigned corner = 0; corner < triangle.size(); ++corner) {
                    const auto position =
                        vertex(static_cast<int>(node), primitive, indexAt(source, primitive, index + corner));
                    triangle[corner] = XMVectorSet(position.x, position.y, position.z, 1);
                }
                float hitDistance = 0;
                if (TriangleTests::Intersects(origin, direction, triangle[0], triangle[1], triangle[2], hitDistance) &&
                    hitDistance < closest) {
                    closest = hitDistance;
                    selected = static_cast<int>(node);
                }
            }
        }
    }
    if (selected >= 0) {
        XMFLOAT3 position;
        XMStoreFloat3(&position, origin + direction * closest);
        hit = {position.x, position.y, position.z};
    }
}

Engine::Engine(unsigned width, unsigned height, std::uint32_t low, std::int32_t high, std::uint64_t budget,
               const QString& asset, const QString& cachePath, const QJsonObject& options)
    : impl_(std::make_unique<Impl>(width, height, low, high, budget, asset, cachePath, options)) {}

Engine::~Engine() = default;

void Engine::configure(const QJsonObject& options) {
    impl_->configure(options);
}

void Engine::input(const QJsonObject& event) {
    const auto kind = event.value("kind").toInt(-1);
    const double x = event.value("x").toDouble(), y = event.value("y").toDouble();
    require(
        kind >= 0 && kind <= 6 && std::isfinite(x) && std::isfinite(y) && std::abs(x) <= 65536 && std::abs(y) <= 65536,
        "Invalid Scene3D input event");
    if ((impl_->fountain || impl_->waves) &&
        ((kind == 1 && (event.value("buttons").toInt() & 1)) || kind == 4 || (kind == 0 && impl_->dragging))) {
        const auto manual = impl_->fountain ? impl_->fountain->beginManualCamera() : impl_->waves->beginManualCamera();
        impl_->yaw = manual[0];
        impl_->pitch = manual[1];
        impl_->distance = manual[2];
    }
    if (kind == 1 && (event.value("buttons").toInt() & 1)) {
        impl_->dragging = true;
        impl_->pickPending = true;
        impl_->pickX = x;
        impl_->pickY = y;
    } else if (kind == 2 || kind == 5 || kind == 6) {
        impl_->dragging = false;
    } else if (kind == 0 && impl_->dragging) {
        impl_->yaw += float((x - impl_->pointerX) * 4);
        impl_->pitch = std::clamp(impl_->pitch + float((y - impl_->pointerY) * 3),
                                  impl_->fountain ? .15f
                                  : impl_->waves  ? -1.f
                                                  : -1.4f,
                                  impl_->fountain ? 1.1f
                                  : impl_->waves  ? 1.f
                                                  : 1.4f);
    } else if (kind == 4) {
        const auto wheel = event.value("wheel").toDouble();
        require(std::isfinite(wheel) && std::abs(wheel) <= 12000, "Invalid Scene3D wheel input");
        impl_->distance =
            std::clamp(impl_->distance * std::exp(float(-wheel / 120.0 * 0.1)),
                       (impl_->fountain || impl_->waves) ? 3.7f : 1.3f, (impl_->fountain || impl_->waves) ? 8.f : 20.f);
    } else if (kind == 3) {
        if (impl_->fountain) {
            impl_->fountain->beginManualCamera();
        } else if (impl_->waves) {
            impl_->waves->beginManualCamera();
        }
        impl_->yaw = float(impl_->options.value("yaw").toDouble(.45));
        impl_->pitch = float(impl_->options.value("pitch").toDouble(.25));
        impl_->distance = float(impl_->options.value("distance").toDouble(4));
        impl_->dragging = false;
        if (!impl_->entities.empty()) {
            impl_->worldCommand({{"type", "reset"}});
        }
    }
    impl_->pointerX = x;
    impl_->pointerY = y;
}

void Engine::render(double seconds, double simulationSeconds) {
    impl_->render(seconds, simulationSeconds < 0 ? seconds : simulationSeconds);
}

void Engine::worldCommand(const QJsonObject& command) {
    impl_->worldCommand(command);
}

bool Engine::needsFrame() const {
    if (impl_->waves && !impl_->waves->active()) {
        return false;
    }
    if (impl_->fountain || impl_->waves) {
        return !impl_->options.value("paused").toBool() && impl_->options.value("animate").toBool() &&
               impl_->options.value("speed").toDouble(1) > 0;
    }
    return !impl_->options.value("paused").toBool() && ((impl_->clip >= 0 && impl_->options.value("animate").toBool() &&
                                                         impl_->options.value("speed").toDouble(1) > 0) ||
                                                        impl_->physicsActive());
}

void Engine::saveCache() {
    impl_->cache->save();
}

QJsonObject Engine::information() const {
    if (impl_->fountain || impl_->waves) {
        auto result = frameInformation();
        const QJsonArray clips{impl_->spaceCreature ? "Space creature"
                               : impl_->waves       ? "Audio waves"
                                                    : "Water choreography"};
        result["animations"] = clips;
        result["animationLabels"] = QString::fromUtf8(QJsonDocument(clips).toJson(QJsonDocument::Compact));
        result["adapter"] = QString::fromStdString(impl_->device->name());
        result["backend"] = "Diligent D3D11 hardware FL11_0";
        result["gpuAccounting"] = "Descriptor payload and bounded engine allowance; excludes driver memory.";
        return result;
    }
    QJsonArray clips;
    for (const auto& animation : impl_->model->Animations) {
        clips.append(QString::fromStdString(animation.Name).left(256));
    }
    QByteArray labels;
    for (int limit = 32; limit >= 1; limit /= 2) {
        QJsonArray names;
        for (int index = 0; index < clips.size(); ++index) {
            const auto name = clips[index].toString();
            names.append(name.isEmpty()        ? QString("Animation %1").arg(index + 1)
                         : name.size() > limit ? name.left(limit) + QChar(0x2026)
                                               : name);
        }
        labels = QJsonDocument(names).toJson(QJsonDocument::Compact);
        if (labels.size() < 2048) {
            break;
        }
    }
    const auto& statistics = impl_->assets->statistics();
    auto result =
        QJsonObject{{"animations", clips},
                    {"animationLabels", QString::fromUtf8(labels)},
                    {"triangles", static_cast<int>(statistics.triangles)},
                    {"nodes", static_cast<int>(statistics.nodes)},
                    {"joints", static_cast<int>(statistics.joints)},
                    {"morphTargets", static_cast<int>(statistics.morphTargets)},
                    {"fileBytes", QString::number(statistics.fileBytes)},
                    {"decodedTextureBytes", QString::number(statistics.decodedTextureBytes)},
                    {"gpuBytes", QString::number(impl_->charged + (impl_->shadows ? 4ull * 1024 * 1024 : 0))},
                    {"gpuAccounting",
                     "Descriptor payload and bounded engine allowance; excludes driver memory; not VRAM telemetry."},
                    {"adapter", QString::fromStdString(impl_->device->name())},
                    {"backend", "Diligent D3D11 hardware FL11_0"},
                    {"selectedNode", impl_->selected},
                    {"hit", QJsonArray{impl_->hit.x, impl_->hit.y, impl_->hit.z}},
                    {"yaw", impl_->yaw},
                    {"pitch", impl_->pitch},
                    {"distance", impl_->distance}};
    result["world"] = impl_->worldSnapshot;
    result["physicsActive"] = impl_->physicsActive();
    return result;
}

QJsonObject Engine::frameInformation() const {
    auto result = QJsonObject{{"gpuBytes", QString::number(gpuBytes())},
                              {"selectedNode", impl_->selected},
                              {"hit", QJsonArray{impl_->hit.x, impl_->hit.y, impl_->hit.z}},
                              {"yaw", impl_->yaw},
                              {"pitch", impl_->pitch},
                              {"distance", impl_->distance}};
    if (impl_->fountain) {
        result["fountain"] =
            impl_->options.value("diagnostics").toBool() ? impl_->fountain->information() : QJsonObject{{"version", 1}};
    }
    if (impl_->waves) {
        result[impl_->spaceCreature ? "spaceCreature" : "audioWaves"] =
            impl_->options.value("diagnostics").toBool() ? impl_->waves->information() : QJsonObject{{"version", 1}};
    }
    result["world"] = impl_->worldSnapshot;
    result["physicsActive"] = impl_->physicsActive();
    result["continuous"] = needsFrame();
    if (impl_->selected >= 0 && impl_->selected < int(impl_->nodeEntities.size())) {
        const int entity = impl_->nodeEntities[impl_->selected];
        if (entity >= 0) {
            result["selectedEntity"] = impl_->entities[entity].id;
        }
    }
    return result;
}

ID3D11Device* Engine::device() const {
    return impl_->device->native();
}

ID3D11DeviceContext* Engine::context() const {
    return impl_->device->immediate();
}

ID3D11Texture2D* Engine::output() const {
    return impl_->nativeOutput.Get();
}

std::uint64_t Engine::gpuBytes() const {
    return impl_->charged + (impl_->shadows ? 4ull * 1024 * 1024 : 0);
}

}  // namespace cd::scene3d
