#pragma once
#include <filesystem>
#include <functional>
#include <memory>

#include "sdk/services/Scene3D.h"

class QJsonObject;

namespace cdsdk {
// Standalone preview/export only. Normal Desktop rendering never reads pixels.
class PreviewScene3D final {
public:
    PreviewScene3D(std::filesystem::path root, std::function<void()> changed);
    ~PreviewScene3D();
    CdResult configure(const CdScene3DOptions* options);
    CdResult configureWorld(const CdScene3DOptions* options, const char* json, uint32_t bytes);
    CdResult worldSnapshot(char* json, uint32_t capacity, uint32_t* needed) const;
    CdResult worldCommand(const char* json, uint32_t bytes);
    CdResult snapshot(CdScene3DStatus* output) const;
    CdResult input(const CdInput* event);
    bool active() const;
    bool captureReady() const;
    CdRect bounds() const;
    void pause(bool paused);
    void tick();
    bool render(const CdFrame& frame);

private:
    CdResult applyConfiguration(const CdScene3DOptions* options, const QJsonObject& world, const QJsonObject& state);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cdsdk
