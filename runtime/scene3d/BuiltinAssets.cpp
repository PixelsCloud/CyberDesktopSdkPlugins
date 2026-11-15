#include <DiligentTools/ThirdParty/tinygltf/tiny_gltf.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "runtime/scene3d/Assets.h"

namespace cd::scene3d {
namespace {
constexpr float kPi = 3.14159265358979323846f;

struct MeshData {
    std::vector<float> positions, normals, uv;
    std::vector<std::uint32_t> indices;
};

MeshData cube() {
    MeshData mesh;
    for (unsigned axis = 0; axis < 3; ++axis) {
        for (const float sign : {-1.f, 1.f}) {
            const auto first = uint32_t(mesh.positions.size() / 3);
            for (const auto uv : {std::array<float, 2>{0, 0}, {1, 0}, {1, 1}, {0, 1}}) {
                std::array<float, 3> position{}, normal{};
                position[axis] = .5f * sign;
                position[(axis + 1) % 3] = uv[0] - .5f;
                position[(axis + 2) % 3] = uv[1] - .5f;
                normal[axis] = sign;
                mesh.positions.insert(mesh.positions.end(), position.begin(), position.end());
                mesh.normals.insert(mesh.normals.end(), normal.begin(), normal.end());
                mesh.uv.insert(mesh.uv.end(), uv.begin(), uv.end());
            }
            if (sign > 0) {
                mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
            } else {
                mesh.indices.insert(mesh.indices.end(), {first, first + 2, first + 1, first, first + 3, first + 2});
            }
        }
    }
    return mesh;
}

MeshData surface(bool ring) {
    MeshData mesh;
    constexpr unsigned columns = 48, rows = 24;
    for (unsigned y = 0; y <= rows; ++y) {
        const float v = float(y) / rows;
        const float latitude = v * (ring ? 2 * kPi : kPi);
        for (unsigned x = 0; x <= columns; ++x) {
            const float u = float(x) / columns;
            const float longitude = u * 2 * kPi;
            const float radial = ring ? 1.1f + 0.035f * std::cos(latitude) : std::sin(latitude);
            const float height = ring ? 0.035f * std::sin(latitude) : std::cos(latitude);
            mesh.positions.insert(mesh.positions.end(),
                                  {radial * std::cos(longitude), height, radial * std::sin(longitude)});
            mesh.normals.insert(mesh.normals.end(), {std::cos(longitude) * (ring ? std::cos(latitude) : radial),
                                                     ring ? std::sin(latitude) : height,
                                                     std::sin(longitude) * (ring ? std::cos(latitude) : radial)});
            mesh.uv.insert(mesh.uv.end(), {u, v});
        }
    }
    for (unsigned y = 0; y < rows; ++y) {
        for (unsigned x = 0; x < columns; ++x) {
            const auto first = y * (columns + 1) + x;
            const auto next = first + columns + 1;
            if (ring) {
                mesh.indices.insert(mesh.indices.end(), {first, next, first + 1, first + 1, next, next + 1});
            } else {
                mesh.indices.insert(mesh.indices.end(), {first, first + 1, next, first + 1, next + 1, next});
            }
        }
    }
    return mesh;
}

int accessor(tinygltf::Model& model, const void* values, std::size_t bytes, std::size_t count, int type,
             int component = TINYGLTF_COMPONENT_TYPE_FLOAT) {
    auto& data = model.buffers[0].data;
    while (data.size() % 4) {
        data.push_back(0);
    }
    tinygltf::BufferView view;
    view.buffer = 0;
    view.byteOffset = data.size();
    view.byteLength = bytes;
    const auto* source = static_cast<const unsigned char*>(values);
    data.insert(data.end(), source, source + bytes);
    model.bufferViews.push_back(view);
    tinygltf::Accessor result;
    result.bufferView = static_cast<int>(model.bufferViews.size()) - 1;
    result.componentType = component;
    result.count = count;
    result.type = type;
    model.accessors.push_back(result);
    return static_cast<int>(model.accessors.size()) - 1;
}

int appendMesh(tinygltf::Model& model, const MeshData& data, int material) {
    const auto vertices = data.positions.size() / 3;
    tinygltf::Primitive primitive;
    primitive.mode = TINYGLTF_MODE_TRIANGLES;
    primitive.material = material;
    primitive.attributes["POSITION"] =
        accessor(model, data.positions.data(), data.positions.size() * sizeof(float), vertices, TINYGLTF_TYPE_VEC3);
    auto& positions = model.accessors.back();
    positions.minValues = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max(),
                           std::numeric_limits<double>::max()};
    positions.maxValues = {-std::numeric_limits<double>::max(), -std::numeric_limits<double>::max(),
                           -std::numeric_limits<double>::max()};
    for (std::size_t index = 0; index < vertices; ++index) {
        for (int axis = 0; axis < 3; ++axis) {
            positions.minValues[axis] = std::min(positions.minValues[axis], double(data.positions[index * 3 + axis]));
            positions.maxValues[axis] = std::max(positions.maxValues[axis], double(data.positions[index * 3 + axis]));
        }
    }
    primitive.attributes["NORMAL"] =
        accessor(model, data.normals.data(), data.normals.size() * sizeof(float), vertices, TINYGLTF_TYPE_VEC3);
    primitive.attributes["TEXCOORD_0"] =
        accessor(model, data.uv.data(), data.uv.size() * sizeof(float), vertices, TINYGLTF_TYPE_VEC2);
    primitive.indices = accessor(model, data.indices.data(), data.indices.size() * sizeof(std::uint32_t),
                                 data.indices.size(), TINYGLTF_TYPE_SCALAR, TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT);
    tinygltf::Mesh mesh;
    mesh.primitives.push_back(std::move(primitive));
    model.meshes.push_back(std::move(mesh));
    return static_cast<int>(model.meshes.size()) - 1;
}

void addAnimation(tinygltf::Model& model, int node, const std::string& path, const std::vector<float>& values,
                  int valueType, const std::string& name) {
    const std::array<float, 3> times{0, 1, 2};
    tinygltf::Animation animation;
    animation.name = name;
    tinygltf::AnimationSampler sampler;
    sampler.input = accessor(model, times.data(), sizeof(times), times.size(), TINYGLTF_TYPE_SCALAR);
    sampler.output = accessor(model, values.data(), values.size() * sizeof(float),
                              values.size() / tinygltf::GetNumComponentsInType(valueType), valueType);
    sampler.interpolation = "LINEAR";
    animation.samplers.push_back(sampler);
    tinygltf::AnimationChannel channel;
    channel.target_node = node;
    channel.target_path = path;
    channel.sampler = 0;
    animation.channels.push_back(channel);
    model.animations.push_back(std::move(animation));
}
}  // namespace

std::vector<unsigned char> createBuiltinAsset(const std::string& kind) {
    if (kind != "orbit" && kind != "morph" && kind != "skin" && kind != "cube" && kind != "sphere") {
        throw std::runtime_error("Unknown built-in Scene3D asset");
    }
    tinygltf::Model model;
    model.asset.version = "2.0";
    model.asset.generator = "CyberDesktop Scene3D self-authored geometry";
    model.buffers.emplace_back();
    for (const auto color : {std::array<double, 3>{0.12, 0.38, 0.9}, {0.95, 0.55, 0.16}, {0.08, 0.1, 0.14}}) {
        tinygltf::Material material;
        material.pbrMetallicRoughness.baseColorFactor = {color[0], color[1], color[2], 1};
        material.pbrMetallicRoughness.metallicFactor = 0.85;
        material.pbrMetallicRoughness.roughnessFactor = 0.24;
        model.materials.push_back(material);
    }
    if (kind == "cube" || kind == "sphere") {
        auto geometry = kind == "cube" ? cube() : surface(false);
        if (kind == "sphere") {
            for (auto& coordinate : geometry.positions) {
                coordinate *= .5f;
            }
        }
        tinygltf::Node node;
        node.name = kind;
        node.mesh = appendMesh(model, geometry, 0);
        model.nodes.push_back(std::move(node));
        model.scenes.emplace_back();
        model.scenes.back().nodes = {0};
        model.defaultScene = 0;
        std::ostringstream output(std::ios::out | std::ios::binary);
        tinygltf::TinyGLTF writer;
        if (!writer.WriteGltfSceneToStream(&model, output, false, true)) {
            throw std::runtime_error("Could not encode a built-in Scene3D primitive");
        }
        const auto bytes = output.str();
        return {bytes.begin(), bytes.end()};
    }
    const auto sphere = surface(false);
    const int mainMesh = appendMesh(model, sphere, 0);
    const int orbitMesh = appendMesh(model, sphere, 1);
    const int ringMesh = appendMesh(model, surface(true), 1);
    const int baseMesh = appendMesh(model, sphere, 2);
    tinygltf::Node root;
    root.name = "Orbit assembly";
    root.children = {1, 2, 3, 4, 5};
    model.nodes.push_back(root);
    tinygltf::Node center;
    center.name = "Main sphere";
    center.mesh = mainMesh;
    center.scale = {0.65, 0.65, 0.65};
    center.translation = {0, 0.05, 0};
    model.nodes.push_back(center);
    tinygltf::Node satellite;
    satellite.name = "Orbiting sphere";
    satellite.mesh = orbitMesh;
    satellite.scale = {0.18, 0.18, 0.18};
    satellite.translation = {1.1, 0, 0};
    model.nodes.push_back(satellite);
    for (const float angle : {0.55f, -0.55f}) {
        tinygltf::Node ring;
        ring.name = "Orbital ring";
        ring.mesh = ringMesh;
        ring.rotation = {std::sin(angle / 2), 0, 0, std::cos(angle / 2)};
        model.nodes.push_back(ring);
    }
    tinygltf::Node base;
    base.name = "Shadow receiving pedestal";
    base.mesh = baseMesh;
    base.scale = {1.4, 0.035, 1.25};
    base.translation = {0, -0.75, 0};
    model.nodes.push_back(base);
    tinygltf::Scene scene;
    scene.nodes.push_back(0);
    model.scenes.push_back(scene);
    model.defaultScene = 0;
    if (kind == "morph") {
        std::vector<float> delta = sphere.positions;
        for (std::size_t vertex = 0; vertex < delta.size() / 3; ++vertex) {
            delta[vertex * 3] *= 0.35f;
            delta[vertex * 3 + 1] *= -0.25f;
            delta[vertex * 3 + 2] *= 0.35f;
        }
        const int target =
            accessor(model, delta.data(), delta.size() * sizeof(float), delta.size() / 3, TINYGLTF_TYPE_VEC3);
        model.meshes[mainMesh].primitives[0].targets.push_back({{"POSITION", target}});
        model.meshes[mainMesh].weights = {0};
        addAnimation(model, 1, "weights", {0, 1, 0}, TINYGLTF_TYPE_SCALAR, "Morph pulse");
    } else if (kind == "skin") {
        const auto count = sphere.positions.size() / 3;
        std::vector<std::uint16_t> joints(count * 4, 0);
        std::vector<float> weights(count * 4, 0);
        for (std::size_t vertex = 0; vertex < count; ++vertex) {
            joints[vertex * 4 + 1] = 1;
            const float weight = std::clamp(sphere.positions[vertex * 3 + 1] * 0.5f + 0.5f, 0.0f, 1.0f);
            weights[vertex * 4] = 1 - weight;
            weights[vertex * 4 + 1] = weight;
        }
        auto& primitive = model.meshes[mainMesh].primitives[0];
        primitive.attributes["JOINTS_0"] = accessor(model, joints.data(), joints.size() * sizeof(std::uint16_t), count,
                                                    TINYGLTF_TYPE_VEC4, TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT);
        primitive.attributes["WEIGHTS_0"] =
            accessor(model, weights.data(), weights.size() * sizeof(float), count, TINYGLTF_TYPE_VEC4);
        model.nodes[1].skin = 0;
        model.nodes[0].children.push_back(6);
        tinygltf::Node first;
        first.children = {7};
        model.nodes.push_back(first);
        model.nodes.emplace_back();
        const std::array<float, 32> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
                                             1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        tinygltf::Skin skin;
        skin.joints = {6, 7};
        skin.inverseBindMatrices = accessor(model, identity.data(), sizeof(identity), 2, TINYGLTF_TYPE_MAT4);
        model.skins.push_back(skin);
        addAnimation(model, 7, "rotation", {0, 0, -0.3f, 0.9539392f, 0, 0, 0.3f, 0.9539392f, 0, 0, -0.3f, 0.9539392f},
                     TINYGLTF_TYPE_VEC4, "Skin sway");
    } else {
        addAnimation(model, 0, "rotation", {0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, -1}, TINYGLTF_TYPE_VEC4, "Orbit");
    }
    tinygltf::TinyGLTF writer;
    std::ostringstream output(std::ios::out | std::ios::binary);
    if (!writer.WriteGltfSceneToStream(&model, output, false, true)) {
        throw std::runtime_error("Could not encode the built-in Scene3D asset");
    }
    const auto bytes = output.str();
    return {reinterpret_cast<const unsigned char*>(bytes.data()),
            reinterpret_cast<const unsigned char*>(bytes.data()) + bytes.size()};
}

}  // namespace cd::scene3d
