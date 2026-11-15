#include "runtime/scene3d/Assets.h"

#include <DiligentTools/ThirdParty/tinygltf/tiny_gltf.h>

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixelFormat>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "runtime/scene3d/WorldAssets.h"
#include "runtime/scene3d/WorldProtocol.h"

namespace cd::scene3d {
namespace {
constexpr std::uint64_t kFileBudget = 64ull * 1024 * 1024;
constexpr std::uint64_t kTextureBudget = 128ull * 1024 * 1024;
constexpr std::uint32_t kMaxVertices = 750000;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void validateAccessor(const tinygltf::Model& model, const tinygltf::Accessor& accessor) {
    require(!accessor.sparse.isSparse, "Sparse accessors are not part of the supported Scene3D subset");
    require(accessor.count <= kMaxVertices && accessor.bufferView >= 0 &&
                accessor.bufferView < int(model.bufferViews.size()),
            "Invalid glTF accessor size or buffer view");
    const auto& view = model.bufferViews[accessor.bufferView];
    require(view.buffer >= 0 && view.buffer < int(model.buffers.size()), "Invalid glTF buffer index");
    const auto& data = model.buffers[view.buffer].data;
    const int components = tinygltf::GetNumComponentsInType(accessor.type);
    const int bytes = tinygltf::GetComponentSizeInBytes(accessor.componentType);
    const int stride = accessor.ByteStride(view);
    require(components > 0 && bytes > 0 && stride >= components * bytes && stride <= 256,
            "Invalid glTF accessor stride");
    const std::uint64_t length = accessor.count ? (accessor.count - 1) * stride + components * bytes : 0;
    require(view.byteOffset <= data.size() && view.byteLength <= data.size() - view.byteOffset &&
                accessor.byteOffset <= view.byteLength && length <= view.byteLength - accessor.byteOffset,
            "glTF accessor exceeds its buffer");
    if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
        for (std::size_t index = 0; index < accessor.count; ++index) {
            const auto* value = data.data() + view.byteOffset + accessor.byteOffset + index * stride;
            for (int component = 0; component < components; ++component) {
                float number = 0;
                std::memcpy(&number, value + component * sizeof(float), sizeof(float));
                require(std::isfinite(number) && std::abs(number) <= 1e8f, "Non-finite or excessive glTF data");
            }
        }
    }
}

void validateModel(const tinygltf::Model& model, AssetStatistics& statistics) {
    require(model.asset.version == "2.0", "Only glTF 2.0 is supported");
    require(!model.nodes.empty() && model.nodes.size() <= 2048 && model.meshes.size() <= 256 &&
                model.materials.size() <= 256 && model.textures.size() <= 128 && model.animations.size() <= 64 &&
                model.accessors.size() <= 8192 && model.buffers.size() <= 256 && model.bufferViews.size() <= 8192,
            "glTF object count exceeds the scene budget");
    for (const auto& extension : model.extensionsRequired) {
        require(extension == "KHR_materials_unlit" || extension == "KHR_texture_transform" ||
                    extension == "KHR_lights_punctual",
                "The asset requires an unsupported glTF extension");
    }
    statistics.nodes = static_cast<std::uint32_t>(model.nodes.size());
    for (const auto& accessor : model.accessors) {
        validateAccessor(model, accessor);
    }
    std::vector<unsigned char> parents(model.nodes.size(), 0);
    for (const auto& node : model.nodes) {
        require(node.mesh >= -1 && node.mesh < int(model.meshes.size()) && node.skin >= -1 &&
                    node.skin < int(model.skins.size()),
                "Invalid glTF node mesh or skin");
        require((node.matrix.empty() || node.matrix.size() == 16) &&
                    (node.translation.empty() || node.translation.size() == 3) &&
                    (node.rotation.empty() || node.rotation.size() == 4) &&
                    (node.scale.empty() || node.scale.size() == 3) && node.weights.size() <= 8,
                "Invalid glTF transform or morph weight shape");
        if (!node.rotation.empty()) {
            double length = 0;
            for (double value : node.rotation) {
                length += value * value;
            }
            require(length > .999 && length < 1.001, "glTF rotation quaternion is not normalized");
        }
        for (int child : node.children) {
            require(child >= 0 && child < int(model.nodes.size()) && !parents[child]++,
                    "Invalid glTF hierarchy or multiple node parents");
        }
        for (const auto* values : {&node.matrix, &node.translation, &node.rotation, &node.scale, &node.weights}) {
            require(std::all_of(values->begin(), values->end(),
                                [](double number) {
                                    return std::isfinite(number) && std::abs(number) <= 1e6;
                                }),
                    "Invalid glTF node transform");
        }
    }
    std::vector<unsigned char> visited(model.nodes.size(), 0);
    std::function<void(int, unsigned)> visit = [&](int index, unsigned depth) {
        require(depth <= 128 && visited[index] != 1, "Cyclic or excessively deep glTF hierarchy");
        if (visited[index] == 2) {
            return;
        }
        visited[index] = 1;
        for (int child : model.nodes[index].children) {
            visit(child, depth + 1);
        }
        visited[index] = 2;
    };
    for (std::size_t index = 0; index < model.nodes.size(); ++index) {
        visit(static_cast<int>(index), 0);
    }
    for (const auto& scene : model.scenes) {
        for (int node : scene.nodes) {
            require(node >= 0 && node < int(model.nodes.size()), "Invalid glTF scene root");
        }
    }
    require(!model.scenes.empty() && model.defaultScene >= -1 && model.defaultScene < int(model.scenes.size()),
            "Invalid glTF default scene");
    for (const auto& skin : model.skins) {
        require(!skin.joints.empty() && skin.joints.size() <= 128 && skin.inverseBindMatrices >= -1 &&
                    skin.inverseBindMatrices < int(model.accessors.size()),
                "glTF skin exceeds the joint budget");
        statistics.joints = std::max(statistics.joints, static_cast<std::uint32_t>(skin.joints.size()));
        for (int joint : skin.joints) {
            require(joint >= 0 && joint < int(model.nodes.size()), "Invalid glTF joint node");
        }
        if (skin.inverseBindMatrices >= 0) {
            const auto& inverse = model.accessors[skin.inverseBindMatrices];
            require(inverse.type == TINYGLTF_TYPE_MAT4 && inverse.count == skin.joints.size(),
                    "Invalid glTF inverse bind matrices");
            require(inverse.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT, "Inverse bind matrices must be float");
        }
    }
    std::uint64_t triangles = 0, vertexBytes = 0, morphBytes = 0;
    for (const auto& mesh : model.meshes) {
        require(mesh.primitives.size() <= 256, "glTF mesh primitive budget exceeded");
        for (const auto& primitive : mesh.primitives) {
            require(primitive.mode == -1 || primitive.mode == TINYGLTF_MODE_TRIANGLES,
                    "Scene3D supports triangle primitives only");
            const auto position = primitive.attributes.find("POSITION");
            require(position != primitive.attributes.end() && position->second >= 0 &&
                        position->second < int(model.accessors.size()),
                    "glTF primitive has no valid positions");
            const auto vertices = model.accessors[position->second].count;
            require(vertices > 0 && model.accessors[position->second].type == TINYGLTF_TYPE_VEC3 &&
                        model.accessors[position->second].componentType == TINYGLTF_COMPONENT_TYPE_FLOAT,
                    "Invalid vertex position shape");
            for (const auto& attribute : primitive.attributes) {
                require(attribute.second >= 0 && attribute.second < int(model.accessors.size()) &&
                            model.accessors[attribute.second].count == vertices,
                        "Invalid glTF vertex attribute count");
                const auto& accessor = model.accessors[attribute.second];
                const auto& semantic = attribute.first;
                const bool floating = accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && !accessor.normalized;
                const bool packed = (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
                                     accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT);
                if (semantic == "NORMAL" || semantic == "TANGENT") {
                    require(
                        floating && accessor.type == (semantic == "NORMAL" ? TINYGLTF_TYPE_VEC3 : TINYGLTF_TYPE_VEC4),
                        "Invalid glTF normal or tangent encoding");
                } else if (semantic == "TEXCOORD_0" || semantic == "TEXCOORD_1") {
                    require(accessor.type == TINYGLTF_TYPE_VEC2 && (floating || (packed && accessor.normalized)),
                            "Invalid glTF UV encoding");
                } else if (semantic == "COLOR_0") {
                    require((accessor.type == TINYGLTF_TYPE_VEC3 || accessor.type == TINYGLTF_TYPE_VEC4) &&
                                (floating || (packed && accessor.normalized)),
                            "Invalid vertex color encoding");
                } else if (semantic == "JOINTS_0" || semantic == "WEIGHTS_0") {
                    require(accessor.type == TINYGLTF_TYPE_VEC4 &&
                                (semantic == "JOINTS_0" ? packed && !accessor.normalized
                                                        : floating || (packed && accessor.normalized)),
                            "Invalid skin vertex encoding");
                } else {
                    require(semantic == "POSITION" || semantic.starts_with('_'),
                            "Unsupported vertex attribute semantic");
                }
            }
            require(primitive.indices >= -1 && primitive.indices < int(model.accessors.size()) &&
                        primitive.material >= -1 && primitive.material < int(model.materials.size()),
                    "Invalid glTF primitive index or material");
            const auto indices = primitive.indices >= 0 ? model.accessors[primitive.indices].count : vertices;
            require(indices % 3 == 0, "Invalid triangle index count");
            if (primitive.indices >= 0) {
                const auto& accessor = model.accessors[primitive.indices];
                require(accessor.type == TINYGLTF_TYPE_SCALAR && !accessor.normalized &&
                            (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
                             accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT ||
                             accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT),
                        "Invalid index component type");
                const auto& view = model.bufferViews[accessor.bufferView];
                const auto& buffer = model.buffers[view.buffer].data;
                const auto bytes = tinygltf::GetComponentSizeInBytes(accessor.componentType);
                for (std::size_t index = 0; index < accessor.count; ++index) {
                    std::uint32_t value = 0;
                    std::memcpy(
                        &value,
                        buffer.data() + view.byteOffset + accessor.byteOffset + index * accessor.ByteStride(view),
                        bytes);
                    require(value < vertices, "A glTF index exceeds the primitive's vertex count");
                }
            }
            triangles += indices / 3;
            vertexBytes += vertices * 128 + indices * 4;
            require(triangles <= 250000 && vertexBytes <= 64ull * 1024 * 1024, "glTF geometry budget exceeded");
            require(primitive.targets.size() <= 8, "glTF morph target budget exceeded");
            if (!primitive.targets.empty()) {
                require(vertices <= 65536, "A morph primitive exceeds the dynamic vertex budget");
                morphBytes += vertices * 48 * (primitive.targets.size() + 1);
                require(morphBytes <= 32ull * 1024 * 1024, "Morph resources exceed their GPU budget");
            }
            statistics.morphTargets =
                std::max(statistics.morphTargets, static_cast<std::uint32_t>(primitive.targets.size()));
            for (const auto& target : primitive.targets) {
                for (const auto& attribute : target) {
                    require((attribute.first == "POSITION" || attribute.first == "NORMAL" ||
                             attribute.first == "TANGENT") &&
                                primitive.attributes.contains(attribute.first) && attribute.second >= 0 &&
                                attribute.second < int(model.accessors.size()) &&
                                model.accessors[attribute.second].count == vertices &&
                                model.accessors[attribute.second].type == TINYGLTF_TYPE_VEC3,
                            "Invalid morph target accessor");
                }
            }
        }
    }
    for (const auto& animation : model.animations) {
        require(animation.channels.size() <= 8192 && animation.samplers.size() <= 8192,
                "glTF animation channel budget exceeded");
        for (const auto& channel : animation.channels) {
            require(channel.target_node >= 0 && channel.target_node < int(model.nodes.size()) && channel.sampler >= 0 &&
                        channel.sampler < int(animation.samplers.size()) &&
                        (channel.target_path == "translation" || channel.target_path == "rotation" ||
                         channel.target_path == "scale" || channel.target_path == "weights"),
                    "Invalid animation channel");
        }
        for (const auto& sampler : animation.samplers) {
            require(sampler.input >= 0 && sampler.input < int(model.accessors.size()) && sampler.output >= 0 &&
                        sampler.output < int(model.accessors.size()) &&
                        model.accessors[sampler.input].type == TINYGLTF_TYPE_SCALAR &&
                        model.accessors[sampler.input].componentType == TINYGLTF_COMPONENT_TYPE_FLOAT &&
                        model.accessors[sampler.output].componentType == TINYGLTF_COMPONENT_TYPE_FLOAT,
                    "Invalid animation sampler");
        }
    }
    require(triangles > 0, "The glTF scene contains no triangle geometry");
    statistics.triangles = static_cast<std::uint32_t>(triangles);
    statistics.estimatedGpuBytes = vertexBytes + morphBytes;
    for (const auto& texture : model.textures) {
        require(texture.source >= 0 && texture.source < int(model.images.size()), "Invalid glTF texture image");
        require(texture.sampler >= -1 && texture.sampler < int(model.samplers.size()), "Invalid texture sampler");
        const auto& image = model.images[texture.source];
        require(image.width > 0 && image.height > 0, "The glTF texture has no validated image dimensions");
        statistics.estimatedGpuBytes += std::uint64_t(image.width) * image.height * 4 * 4 / 3;
    }
    for (const auto& material : model.materials) {
        const auto& pbr = material.pbrMetallicRoughness;
        require(pbr.baseColorFactor.size() == 4 && material.emissiveFactor.size() == 3 &&
                    std::isfinite(pbr.metallicFactor) && pbr.metallicFactor >= 0 && pbr.metallicFactor <= 1 &&
                    std::isfinite(pbr.roughnessFactor) && pbr.roughnessFactor >= 0 && pbr.roughnessFactor <= 1 &&
                    std::isfinite(material.alphaCutoff) && material.alphaCutoff >= 0 &&
                    (material.alphaMode == "OPAQUE" || material.alphaMode == "MASK" || material.alphaMode == "BLEND"),
                "Invalid glTF PBR material");
        for (const auto* factors : {&pbr.baseColorFactor, &material.emissiveFactor}) {
            require(std::all_of(factors->begin(), factors->end(),
                                [](double value) {
                                    return std::isfinite(value) && value >= 0 && value <= 1;
                                }),
                    "Invalid material color factor");
        }
        auto texture = [&](int index, int coordinates) {
            require(index >= -1 && index < int(model.textures.size()) && coordinates >= 0 && coordinates <= 1,
                    "Invalid material texture reference");
        };
        texture(pbr.baseColorTexture.index, pbr.baseColorTexture.texCoord);
        texture(pbr.metallicRoughnessTexture.index, pbr.metallicRoughnessTexture.texCoord);
        texture(material.normalTexture.index, material.normalTexture.texCoord);
        texture(material.occlusionTexture.index, material.occlusionTexture.texCoord);
        texture(material.emissiveTexture.index, material.emissiveTexture.texCoord);
    }
    for (const auto& node : model.nodes) {
        if (node.skin < 0 || node.mesh < 0) {
            continue;
        }
        const auto& skin = model.skins[node.skin];
        for (const auto& primitive : model.meshes[node.mesh].primitives) {
            const auto joints = primitive.attributes.find("JOINTS_0");
            require(joints != primitive.attributes.end() && primitive.attributes.contains("WEIGHTS_0"),
                    "Skinned mesh needs joint indices and weights");
            const auto& accessor = model.accessors[joints->second];
            const auto& view = model.bufferViews[accessor.bufferView];
            const auto* bytes = model.buffers[view.buffer].data.data() + view.byteOffset + accessor.byteOffset;
            for (size_t vertex = 0; vertex < accessor.count; ++vertex) {
                const auto* indices = bytes + vertex * accessor.ByteStride(view);
                for (size_t index = 0; index < 4; ++index) {
                    uint16_t joint = indices[index];
                    if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                        std::memcpy(&joint, indices + index * 2, 2);
                    }
                    require(joint < skin.joints.size(), "Skin joint index is out of range");
                }
            }
        }
    }
}
}  // namespace

struct Assets::Impl {
    tinygltf::Model model;
    AssetStatistics statistics;
    QString root;
    std::string filename;
    mutable QHash<QString, QByteArray> files;
    bool isBuiltin = false;
    QJsonObject world;
    unsigned textureEdge = 4096;
    mutable std::uint64_t readBytes = 0;

    QString resolve(const std::string& path) const;
    bool read(const std::string& path, std::vector<unsigned char>& bytes, std::string& error) const;
};

QString Assets::Impl::resolve(const std::string& path) const {
    const auto name = QString::fromUtf8(path.data(), path.size());
    const auto absolute = QDir::cleanPath(QDir::isAbsolutePath(name) ? name : QDir(root).absoluteFilePath(name));
    if (files.contains(absolute.toCaseFolded())) {
        return absolute;
    }
    if (isBuiltin || name.contains("://")) {
        return {};
    }
    const auto canonical = QFileInfo(absolute).canonicalFilePath();
    if (canonical.isEmpty() || !canonical.startsWith(root + '/', Qt::CaseInsensitive)) {
        return {};
    }
    return canonical;
}

bool Assets::Impl::read(const std::string& path, std::vector<unsigned char>& bytes, std::string& error) const {
    const auto canonical = resolve(path);
    if (canonical.isEmpty()) {
        error = "Scene3D resource escapes its asset root or is missing";
        return false;
    }
    const auto key = canonical.toCaseFolded();
    if (!files.contains(key)) {
        QFile file(canonical);
        if (files.size() >= 256 || file.size() < 0 || std::uint64_t(file.size()) > kFileBudget - readBytes ||
            !file.open(QIODevice::ReadOnly)) {
            error = "Scene3D file budget exceeded or resource cannot be opened";
            return false;
        }
        const auto data = file.read(kFileBudget - readBytes + 1);
        if (std::uint64_t(data.size()) > kFileBudget - readBytes) {
            error = "Scene3D resource changed while loading";
            return false;
        }
        readBytes += data.size();
        files.insert(key, data);
    }
    const auto& data = files[key];
    bytes.assign(reinterpret_cast<const unsigned char*>(data.constData()),
                 reinterpret_cast<const unsigned char*>(data.constData()) + data.size());
    return true;
}

Assets::Assets(const QString& source, unsigned textureEdge, bool keepEncodedImages, const QJsonObject* world)
    : impl_(std::make_unique<Impl>()) {
    impl_->textureEdge = std::clamp(textureEdge, 64U, 4096U);
    QString worldDirectory;
    const auto reference = world ? world->value("source").toString() : QString{};
    const auto requestedSource = reference.isEmpty() ? source : reference;
    if (world && !world->isEmpty() && reference.isEmpty()) {
        impl_->world = *world;
    } else if (requestedSource == "builtin:shared" || requestedSource == "builtin:physics") {
        impl_->world = builtinWorld(requestedSource.mid(8));
    } else if (requestedSource.endsWith(".cdscene", Qt::CaseInsensitive)) {
        const auto canonical = QFileInfo(requestedSource).canonicalFilePath();
        QFile document(canonical);
        require(!canonical.isEmpty() && document.size() <= 48 * 1024 && document.open(QIODevice::ReadOnly),
                "The shared-scene document is missing or exceeds 48 KiB");
        const auto data = document.read(48 * 1024 + 1);
        require(data.size() <= 48 * 1024, "The shared-scene document changed while loading");
        const auto json = QJsonDocument::fromJson(data);
        require(json.isObject(), "Invalid shared-scene document JSON");
        impl_->world = json.object();
        impl_->statistics.fileBytes = std::uint64_t(data.size());
        impl_->statistics.fileCount = 1;
        worldDirectory = QFileInfo(canonical).canonicalPath();
    }
    if (!impl_->world.isEmpty()) {
        const auto json = QJsonDocument(impl_->world).toJson(QJsonDocument::Compact);
        impl_->world = parseWorldConfiguration(json.constData(), uint32_t(json.size()), worldDirectory);
        impl_->model = std::move(*composeWorld(impl_->world, worldDirectory, impl_->textureEdge, impl_->statistics));
        impl_->root = QDir::current().absoluteFilePath("scene3d-world");
    } else {
        impl_->isBuiltin = source.startsWith("builtin:");
        if (impl_->isBuiltin) {
            const auto data = createBuiltinAsset(source.mid(8).toStdString());
            const auto name = QDir::cleanPath(QDir::current().absoluteFilePath("scene3d-builtin/model.glb"));
            impl_->filename = name.toUtf8().toStdString();
            impl_->root = QFileInfo(name).absolutePath();
            impl_->files.insert(name.toCaseFolded(),
                                QByteArray(reinterpret_cast<const char*>(data.data()), data.size()));
            impl_->readBytes = data.size();
        } else {
            const QFileInfo file(source);
            const auto canonical = file.canonicalFilePath();
            require(!canonical.isEmpty() && file.isFile(), "The Scene3D asset is missing");
            impl_->filename = canonical.toUtf8().toStdString();
            impl_->root = QFileInfo(canonical).canonicalPath();
        }
        tinygltf::TinyGLTF loader;
        tinygltf::FsCallbacks callbacks{};
        callbacks.user_data = impl_.get();
        callbacks.FileExists = [](const std::string& path, void* context) {
            return !static_cast<Impl*>(context)->resolve(path).isEmpty();
        };
        callbacks.ExpandFilePath = [](const std::string& path, void*) {
            return path;
        };
        callbacks.ReadWholeFile = [](std::vector<unsigned char>* output, std::string* error, const std::string& path,
                                     void* context) {
            return static_cast<Impl*>(context)->read(path, *output, *error);
        };
        callbacks.WriteWholeFile = [](std::string*, const std::string&, const std::vector<unsigned char>&, void*) {
            return false;
        };
        loader.SetFsCallbacks(callbacks);
        loader.SetImageLoader(
            [](tinygltf::Image* image, int, std::string* error, std::string*, int, int, const unsigned char* encoded,
               int length, void* context) {
                auto& state = *static_cast<Impl*>(context);
                QByteArray bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(encoded), length);
                QBuffer buffer(&bytes);
                buffer.open(QIODevice::ReadOnly);
                QImageReader reader(&buffer);
                reader.setDecideFormatFromContent(true);
                const auto dimensions = reader.size();
                const auto format = reader.format();
                if ((format != "png" && format != "jpeg" && format != "jpg") || dimensions.isEmpty() ||
                    dimensions.width() > 4096 || dimensions.height() > 4096) {
                    *error = "Unsupported or oversized glTF image";
                    return false;
                }
                auto target = dimensions;
                QByteArray payload = bytes;
                QByteArray mime = format == "png" ? "image/png" : "image/jpeg";
                if (std::max(dimensions.width(), dimensions.height()) > int(state.textureEdge)) {
                    target.scale(state.textureEdge, state.textureEdge, Qt::KeepAspectRatio);
                }
                const auto sourceBits = QImage::toPixelFormat(reader.imageFormat()).bitsPerPixel();
                if (target != dimensions || sourceBits == 0 || sourceBits > 32) {
                    reader.setScaledSize(target);
                    const auto scaled = reader.read().convertToFormat(QImage::Format_RGBA8888);
                    if (scaled.isNull()) {
                        *error = "glTF texture decode failed: " + reader.errorString().toStdString();
                        return false;
                    }
                    payload.clear();
                    QBuffer outputBuffer(&payload);
                    outputBuffer.open(QIODevice::WriteOnly);
                    if (!scaled.save(&outputBuffer, "PNG")) {
                        *error = "Could not encode the bounded glTF texture";
                        return false;
                    }
                    target = scaled.size();
                    mime = "image/png";
                }
                const auto decoded = std::uint64_t(target.width()) * target.height() * 4;
                if (decoded > kTextureBudget - state.statistics.decodedTextureBytes) {
                    *error = "The decoded glTF textures exceed their aggregate budget";
                    return false;
                }
                image->uri = ("data:" + mime + ";base64," + payload.toBase64()).toStdString();
                image->bufferView = -1;
                image->mimeType = mime.toStdString();
                image->width = target.width();
                image->height = target.height();
                image->component = 4;
                image->bits = 8;
                image->pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE;
                state.statistics.decodedTextureBytes += decoded;
                return true;
            },
            impl_.get());
        std::string error, warning;
        const bool binary = QString::fromStdString(impl_->filename).endsWith(".glb", Qt::CaseInsensitive);
        const bool loaded = binary ? loader.LoadBinaryFromFile(&impl_->model, &error, &warning, impl_->filename)
                                   : loader.LoadASCIIFromFile(&impl_->model, &error, &warning, impl_->filename);
        if (!loaded) {
            throw std::runtime_error("glTF validation failed: " + error.substr(0, 400));
        }
        impl_->statistics.fileBytes = impl_->readBytes;
        impl_->statistics.fileCount = std::uint32_t(impl_->files.size());
    }
    validateModel(impl_->model, impl_->statistics);
    // Mutable morph vertices cannot share the importer's accessor-keyed vertex
    // allocation with a primitive that has different deltas. Duplicate only
    // accessor descriptors; immutable source buffers are still shared.
    for (auto& mesh : impl_->model.meshes) {
        for (auto& primitive : mesh.primitives) {
            if (primitive.targets.empty()) {
                continue;
            }
            for (auto& attribute : primitive.attributes) {
                require(impl_->model.accessors.size() < 8192, "Morph accessor budget exceeded");
                auto accessor = impl_->model.accessors.at(attribute.second);
                attribute.second = int(impl_->model.accessors.size());
                impl_->model.accessors.push_back(std::move(accessor));
            }
        }
    }
    // The mature writer builds an immutable, self-contained runtime snapshot.
    // Its images are bounded to the actual target pixels before the upstream
    // importer can allocate decoded textures. Original user files stay intact.
    std::ostringstream runtime(std::ios::out | std::ios::binary);
    tinygltf::TinyGLTF writer;
    require(writer.WriteGltfSceneToStream(&impl_->model, runtime, false, true),
            "Cannot create the runtime glTF snapshot");
    const auto snapshot = runtime.str();
    require(snapshot.size() <= 96ull * 1024 * 1024, "The normalized glTF snapshot exceeds its working budget");
    const auto runtimePath = QDir(impl_->root).filePath(".scene3d-runtime.glb");
    impl_->filename = runtimePath.toUtf8().toStdString();
    impl_->files.clear();
    impl_->files.insert(runtimePath.toCaseFolded(), QByteArray(snapshot.data(), snapshot.size()));
    if (!keepEncodedImages) {
        for (auto& image : impl_->model.images) {
            std::string{}.swap(image.uri);
        }
    }
}

Assets::~Assets() = default;

const tinygltf::Model& Assets::model() const {
    return impl_->model;
}

const AssetStatistics& Assets::statistics() const {
    return impl_->statistics;
}

const std::string& Assets::fileName() const {
    return impl_->filename;
}

bool Assets::exists(const char* path) const {
    return path && !impl_->resolve(path).isEmpty();
}

bool Assets::read(const char* path, std::vector<unsigned char>& bytes, std::string& error) const {
    return path && impl_->read(path, bytes, error);
}

bool Assets::builtin() const {
    return impl_->isBuiltin;
}

const QJsonObject& Assets::world() const {
    return impl_->world;
}

}  // namespace cd::scene3d
