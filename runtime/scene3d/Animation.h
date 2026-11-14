#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace Diligent {
struct IRenderDevice;
struct IDeviceContext;

namespace GLTF {
struct Model;
struct ModelCreateInfo;
struct ModelTransforms;
}  // namespace GLTF
}  // namespace Diligent

namespace tinygltf {
struct Primitive;
}

namespace cd::scene3d {
class Assets;

// Adds the glTF weight/CUBICSPLINE gaps to the upstream importer and renderer.
// Ordinary TRS, hierarchy and skin matrices still use Diligent's implementation.
class Animation final {
public:
    explicit Animation(std::shared_ptr<const Assets> assets);
    ~Animation();
    void loaderCallbacks(Diligent::GLTF::ModelCreateInfo& info);
    void initialize(Diligent::IRenderDevice* device, Diligent::GLTF::Model& model);
    void compute(Diligent::GLTF::Model& model, Diligent::GLTF::ModelTransforms& transforms,
                 const std::array<float, 16>& root, unsigned scene, int clip, float time);
    void resetMorphs(Diligent::IDeviceContext* context, Diligent::GLTF::Model& model);
    void morphNode(Diligent::IDeviceContext* context, Diligent::GLTF::Model& model, int sourceNode);
    int nativeNode(int sourceNode) const;
    int sourceNode(int nativeNode) const;
    bool hasMorph(int sourceNode) const;
    float duration(int clip) const;
    std::array<float, 3> position(int sourceNode, const tinygltf::Primitive& primitive, std::size_t vertex) const;
    std::uint64_t gpuBytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::scene3d
