#pragma once
#include <filesystem>
#include <functional>
#include <memory>

#include "sdk/services/Scene3D.h"

namespace cdsdk {
// Standalone preview/export only. Normal Desktop rendering never reads pixels.
class PreviewScene3D final {
public:
    PreviewScene3D(std::filesystem::path root, std::function<void()> changed);
    ~PreviewScene3D();
    CdResult configure(const CdScene3DOptions* options);
    CdResult snapshot(CdScene3DStatus* output) const;
    CdResult input(const CdInput* event);
    bool active() const;
    CdRect bounds() const;
    void pause(bool paused);
    void tick();
    bool render(const CdFrame& frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cdsdk
