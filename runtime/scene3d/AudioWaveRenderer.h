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
class AudioWaveRenderer final {
public:
    AudioWaveRenderer(Diligent::IRenderDevice* device, Diligent::IDeviceContext* context, unsigned width,
                      unsigned height, bool spaceCreature);
    ~AudioWaveRenderer();
    void command(const QJsonObject& command);
    void render(Diligent::ITextureView* color, Diligent::ITextureView* depth, double seconds, double realSeconds,
                float yaw, float pitch, float distance);
    std::array<float, 3> beginManualCamera();
    QJsonObject information() const;
    bool active() const;
    std::uint64_t gpuBytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

const char* audioWaveShaderSource();
}  // namespace cd::scene3d
