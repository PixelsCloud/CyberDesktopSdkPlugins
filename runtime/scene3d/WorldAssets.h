#pragma once

#include <memory>

class QJsonObject;
class QString;

namespace tinygltf {
class Model;
}

namespace cd::scene3d {
struct AssetStatistics;

// All file IO, decoding and index remapping run in the isolated model worker.
// The resulting glTF has one scene, one geometry buffer and stable entity roots.
std::unique_ptr<tinygltf::Model> composeWorld(QJsonObject& description, const QString& directory, unsigned textureEdge,
                                              AssetStatistics& statistics);
QJsonObject builtinWorld(const QString& name);
}  // namespace cd::scene3d
