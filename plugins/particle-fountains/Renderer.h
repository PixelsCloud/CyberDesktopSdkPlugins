#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct CdCreateContext;
struct CdFrame;
struct CdRect;

namespace cdsdk {
struct WidgetAppearance;
}

namespace fountains {
enum class Kind;
struct Frame;
struct FrameView;
struct GpuParticleStats;

cdsdk::WidgetAppearance fountainPalette(Kind kind, const cdsdk::WidgetAppearance& source);

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    void configure(const cdsdk::WidgetAppearance& appearance, bool tonal, bool coloredLights = true,
                   bool wholeLights = false);
    bool render(Kind kind, const Frame& particles, const CdFrame& frame, const CdRect& safe, uint64_t monotonicNs = 0);
    bool render(Kind kind, const FrameView& particles, const CdFrame& frame, const CdRect& safe,
                uint64_t monotonicNs = 0);
    bool save(const std::wstring& path, const CdFrame& frame);
    void gpuParticlesEnabled(bool enabled);
    void releaseGpuParticles();
    void measureGpuParticles(bool enabled);
    GpuParticleStats gpuParticleStats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool renderFrame(Kind kind, const FrameView& particles, const CdFrame& frame, const CdRect& safe,
                     uint64_t monotonicNs, bool allowGpu);
};
}  // namespace fountains
