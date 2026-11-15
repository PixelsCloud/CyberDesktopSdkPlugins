#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class QString;
class QJsonObject;

namespace tinygltf {
class Model;
}

namespace cd::scene3d {

struct AssetStatistics {
    std::uint64_t fileBytes = 0, decodedTextureBytes = 0, estimatedGpuBytes = 0;
    std::uint32_t triangles = 0, nodes = 0, joints = 0, morphTargets = 0, fileCount = 0;
};

class Assets final {
public:
    explicit Assets(const QString& source, unsigned textureEdge = 4096, bool keepEncodedImages = false,
                    const QJsonObject* world = nullptr);
    ~Assets();
    Assets(const Assets&) = delete;
    Assets& operator=(const Assets&) = delete;
    const tinygltf::Model& model() const;
    const AssetStatistics& statistics() const;
    const std::string& fileName() const;
    bool exists(const char* path) const;
    bool read(const char* path, std::vector<unsigned char>& bytes, std::string& error) const;
    bool builtin() const;
    const QJsonObject& world() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Self-authored demonstration meshes and animation, with no third-party assets.
std::vector<unsigned char> createBuiltinAsset(const std::string& kind);

}  // namespace cd::scene3d
