#include "runtime/scene3d/WorldAssets.h"

#include <DiligentTools/ThirdParty/tinygltf/tiny_gltf.h>

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "runtime/scene3d/Assets.h"
#include "sdk/cpp/Scene3DWorld.h"

namespace cd::scene3d {
namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::vector<double> vector(const QJsonObject& object, const char* key, std::vector<double> defaults,
                           double bound = 1000) {
    if (!object.contains(key)) {
        return defaults;
    }
    const auto array = object.value(key).toArray();
    require(array.size() == qsizetype(defaults.size()), "Invalid shared-scene transform dimension");
    for (qsizetype index = 0; index < array.size(); ++index) {
        const double value = array[index].toDouble(std::numeric_limits<double>::quiet_NaN());
        require(std::isfinite(value) && std::abs(value) <= bound, "Non-finite or excessive shared-scene transform");
        defaults[index] = value;
    }
    return defaults;
}

int offset(int value, int base) {
    return value < 0 ? value : value + base;
}

void append(tinygltf::Model& target, tinygltf::Model source, const QJsonObject& entity, int& rootIndex) {
    const int viewBase = int(target.bufferViews.size()), accessorBase = int(target.accessors.size());
    const int imageBase = int(target.images.size()), samplerBase = int(target.samplers.size());
    const int textureBase = int(target.textures.size()), materialBase = int(target.materials.size());
    const int meshBase = int(target.meshes.size()), nodeBase = int(target.nodes.size());
    const int skinBase = int(target.skins.size()), cameraBase = int(target.cameras.size());
    const int lightBase = int(target.lights.size());
    std::vector<size_t> bufferOffsets;
    bufferOffsets.reserve(source.buffers.size());
    auto& bytes = target.buffers.front().data;
    for (auto& buffer : source.buffers) {
        while (bytes.size() % 4) {
            bytes.push_back(0);
        }
        require(buffer.data.size() <= (64ull << 20) - bytes.size(), "Shared-scene geometry exceeds its buffer budget");
        bufferOffsets.push_back(bytes.size());
        bytes.insert(bytes.end(), buffer.data.begin(), buffer.data.end());
    }
    for (auto& value : source.bufferViews) {
        value.byteOffset += bufferOffsets.at(value.buffer);
        value.buffer = 0;
        target.bufferViews.push_back(std::move(value));
    }
    for (auto& value : source.accessors) {
        value.bufferView = offset(value.bufferView, viewBase);
        target.accessors.push_back(std::move(value));
    }
    for (auto& value : source.images) {
        value.bufferView = offset(value.bufferView, viewBase);
        target.images.push_back(std::move(value));
    }
    for (auto& value : source.samplers) {
        target.samplers.push_back(std::move(value));
    }
    for (auto& value : source.textures) {
        value.source = offset(value.source, imageBase);
        value.sampler = offset(value.sampler, samplerBase);
        target.textures.push_back(std::move(value));
    }
    const auto material = entity.value("material").toObject();
    for (auto& value : source.materials) {
        value.pbrMetallicRoughness.baseColorTexture.index =
            offset(value.pbrMetallicRoughness.baseColorTexture.index, textureBase);
        value.pbrMetallicRoughness.metallicRoughnessTexture.index =
            offset(value.pbrMetallicRoughness.metallicRoughnessTexture.index, textureBase);
        value.normalTexture.index = offset(value.normalTexture.index, textureBase);
        value.occlusionTexture.index = offset(value.occlusionTexture.index, textureBase);
        value.emissiveTexture.index = offset(value.emissiveTexture.index, textureBase);
        // The upstream writer emits the typed material fields; discard its
        // legacy compatibility copies to avoid stale texture indices.
        value.values.clear();
        value.additionalValues.clear();
        if (material.contains("color")) {
            const auto color = vector(material, "color", {1, 1, 1, 1}, 1);
            require(std::all_of(color.begin(), color.end(),
                                [](double v) {
                                    return v >= 0;
                                }),
                    "Negative shared-scene material color");
            value.pbrMetallicRoughness.baseColorFactor = color;
            if (color[3] < 1) {
                value.alphaMode = "BLEND";
            }
        }
        if (material.contains("metallic")) {
            const auto metallic = material.value("metallic").toDouble(-1);
            require(std::isfinite(metallic) && metallic >= 0 && metallic <= 1, "Invalid shared-scene metallic factor");
            value.pbrMetallicRoughness.metallicFactor = metallic;
        }
        if (material.contains("roughness")) {
            const auto roughness = material.value("roughness").toDouble(-1);
            require(std::isfinite(roughness) && roughness >= .04 && roughness <= 1, "Invalid shared-scene roughness");
            value.pbrMetallicRoughness.roughnessFactor = roughness;
        }
        target.materials.push_back(std::move(value));
    }
    for (auto& value : source.meshes) {
        for (auto& primitive : value.primitives) {
            primitive.indices = offset(primitive.indices, accessorBase);
            primitive.material = offset(primitive.material, materialBase);
            for (auto& attribute : primitive.attributes) {
                attribute.second += accessorBase;
            }
            for (auto& morph : primitive.targets) {
                for (auto& attribute : morph) {
                    attribute.second += accessorBase;
                }
            }
        }
        target.meshes.push_back(std::move(value));
    }
    for (auto& value : source.nodes) {
        value.mesh = offset(value.mesh, meshBase);
        value.skin = offset(value.skin, skinBase);
        value.camera = offset(value.camera, cameraBase);
        for (auto& child : value.children) {
            child += nodeBase;
        }
        if (auto light = value.extensions.find("KHR_lights_punctual"); light != value.extensions.end()) {
            const auto index = light->second.Get("light").GetNumberAsInt();
            light->second = tinygltf::Value(tinygltf::Value::Object{{"light", tinygltf::Value(index + lightBase)}});
        }
        target.nodes.push_back(std::move(value));
    }
    for (auto& value : source.skins) {
        value.skeleton = offset(value.skeleton, nodeBase);
        value.inverseBindMatrices = offset(value.inverseBindMatrices, accessorBase);
        for (auto& joint : value.joints) {
            joint += nodeBase;
        }
        target.skins.push_back(std::move(value));
    }
    for (auto& value : source.cameras) {
        target.cameras.push_back(std::move(value));
    }
    for (auto& value : source.lights) {
        target.lights.push_back(std::move(value));
    }
    for (const auto& extension : source.extensionsUsed) {
        if (std::find(target.extensionsUsed.begin(), target.extensionsUsed.end(), extension) ==
            target.extensionsUsed.end()) {
            target.extensionsUsed.push_back(extension);
        }
    }
    for (const auto& extension : source.extensionsRequired) {
        if (std::find(target.extensionsRequired.begin(), target.extensionsRequired.end(), extension) ==
            target.extensionsRequired.end()) {
            target.extensionsRequired.push_back(extension);
        }
    }
    if (!source.animations.empty()) {
        const int clip = entity.value("animation").toInt(0);
        require(clip >= 0 && clip < int(source.animations.size()), "Shared-scene entity animation is unavailable");
        auto& master = target.animations.front();
        auto animation = std::move(source.animations[clip]);
        const int samplerOffset = int(master.samplers.size());
        for (auto& sampler : animation.samplers) {
            sampler.input += accessorBase;
            sampler.output += accessorBase;
            master.samplers.push_back(std::move(sampler));
        }
        for (auto& channel : animation.channels) {
            channel.sampler += samplerOffset;
            channel.target_node += nodeBase;
            master.channels.push_back(std::move(channel));
        }
    }
    tinygltf::Node root;
    root.name = "entity:" + entity.value("id").toString().toStdString();
    root.translation = vector(entity, "position", {0, 0, 0});
    root.rotation = vector(entity, "rotation", {0, 0, 0, 1}, 1);
    root.scale = vector(entity, "scale", {1, 1, 1}, 100);
    double norm = 0;
    for (double component : root.rotation) {
        norm += component * component;
    }
    require(std::abs(norm - 1) < .001 && std::all_of(root.scale.begin(), root.scale.end(),
                                                     [](double v) {
                                                         return v >= .001;
                                                     }),
            "Shared-scene rotation or scale is invalid");
    for (const auto child : source.scenes.at(std::max(0, source.defaultScene)).nodes) {
        root.children.push_back(child + nodeBase);
    }
    rootIndex = int(target.nodes.size());
    target.nodes.push_back(std::move(root));
}

}  // namespace

std::unique_ptr<tinygltf::Model> composeWorld(QJsonObject& description, const QString& directory, unsigned textureEdge,
                                              AssetStatistics& statistics) {
    require(description.value("version").toInt() == 1, "Unsupported shared-scene document version");
    auto entities = description.value("entities").toArray();
    require(!entities.isEmpty() && entities.size() <= 32, "Shared scenes require 1..32 entities");
    require(description.value("constraints").toArray().size() <= 64, "Shared-scene constraint budget exceeded");
    auto model = std::make_unique<tinygltf::Model>();
    model->asset.version = "2.0";
    model->asset.generator = "CyberDesktop shared Scene3D";
    model->buffers.emplace_back();
    model->scenes.emplace_back();
    model->defaultScene = 0;
    model->animations.emplace_back();
    model->animations.front().name = "Shared scene";
    QSet<QString> identities;
    for (qsizetype index = 0; index < entities.size(); ++index) {
        auto value = entities[index].toObject();
        const auto id = value.value("id").toString();
        require(!id.isEmpty() && id.size() <= 64 && !identities.contains(id), "Shared-scene entity IDs must be unique");
        identities.insert(id);
        auto asset = value.value("asset").toString();
        require(!asset.isEmpty() && asset.size() <= 4096 && !asset.endsWith(".cdscene", Qt::CaseInsensitive) &&
                    !asset.startsWith("world:") && asset != "builtin:container" && asset != "builtin:shared" &&
                    asset != "builtin:physics",
                "Nested shared scenes are not allowed");
        if (!asset.startsWith("builtin:")) {
            asset =
                QFileInfo(QDir::isAbsolutePath(asset) ? asset : QDir(directory).filePath(asset)).canonicalFilePath();
            require(!asset.isEmpty(), "Shared-scene entity asset is missing");
            if (!directory.isEmpty()) {
                require(asset.startsWith(directory + '/', Qt::CaseInsensitive),
                        "Shared-scene entity escapes its document root");
            }
        }
        Assets source(asset, textureEdge, true);
        const auto& costs = source.statistics();
        require(costs.fileBytes <= (64ull << 20) - statistics.fileBytes &&
                    costs.decodedTextureBytes <= (128ull << 20) - statistics.decodedTextureBytes &&
                    costs.fileCount <= 256u - statistics.fileCount,
                "Shared-scene aggregate asset budget exceeded");
        statistics.fileBytes += costs.fileBytes;
        statistics.fileCount += costs.fileCount;
        statistics.decodedTextureBytes += costs.decodedTextureBytes;
        int root = -1;
        append(*model, source.model(), value, root);
        value["node"] = root;
        value["asset"] = asset;
        entities[index] = value;
    }
    for (const auto& value : entities) {
        const auto object = value.toObject();
        const int root = object.value("node").toInt();
        const auto parent = object.value("parent").toString();
        if (parent.isEmpty()) {
            model->scenes.front().nodes.push_back(root);
        } else {
            require(parent != object.value("id").toString(), "Shared-scene entity cannot parent itself");
            const auto found = std::find_if(entities.begin(), entities.end(), [&](const auto& candidate) {
                return candidate.toObject().value("id").toString() == parent;
            });
            require(found != entities.end(), "Shared-scene parent is missing");
            model->nodes.at(found->toObject().value("node").toInt()).children.push_back(root);
        }
    }
    if (model->animations.front().channels.empty()) {
        model->animations.clear();
    }
    description["entities"] = entities;
    return model;
}

QJsonObject builtinWorld(const QString& name) {
    const auto encoded = cdsdk::scene3DWorldPreset(name.toStdString());
    require(!encoded.empty(), "Unknown shared-scene preset");
    return QJsonDocument::fromJson(QByteArray::fromRawData(encoded.data(), qsizetype(encoded.size()))).object();
}
}  // namespace cd::scene3d
