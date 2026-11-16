#pragma once

#include <array>
#include <cstdint>
#include <memory>

class QJsonObject;

namespace Diligent {
struct IRenderDevice;
struct IDeviceContext;
struct ITextureView;
}  // namespace Diligent

namespace cd::scene3d {
// Procedural fountain effect; owned entirely by the isolated Scene3D worker.
class FountainRenderer final {
public:
    FountainRenderer(Diligent::IRenderDevice* device, Diligent::IDeviceContext* context, unsigned width,
                     unsigned height);
    ~FountainRenderer();
    void command(const QJsonObject& command);
    void render(Diligent::ITextureView* color, Diligent::ITextureView* depth, double seconds, double cameraSeconds,
                float yaw, float pitch, float distance);
    QJsonObject information() const;
    std::uint64_t gpuBytes() const;
    std::array<float, 3> beginManualCamera();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::scene3d
