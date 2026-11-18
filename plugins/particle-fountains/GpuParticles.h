#pragma once

#include <array>
#include <cstdint>
#include <memory>

struct CdCreateContext;
struct CdFrame;

namespace cybercanvas {
struct ResourceAccount;
}

namespace fountains {
struct FrameView;

struct GpuParticleParameters {
    float output[2]{}, origin[2]{};
    float clipMinimum[2]{}, clipMaximum[2]{};
    float unit = 1, dpi = 1, interpolation = 1;
    uint32_t count = 0;
    uint32_t phase = 0, nozzles = 1, mainStart = 0, flags = 0;
    std::array<uint32_t, 4> colors{};
    uint32_t highlight = 0, atlasWidth = 0, atlasHeight = 0;
    float inverseNozzles = 1;
    float positionStretch[2]{1, 1}, reserved[2]{};
};

struct GpuParticleStats {
    uint64_t draws = 0, uploads = 0, uploadBytes = 0, uploadNs = 0, submitNs = 0;
    uint64_t failures = 0, residentBytes = 0;
    uint64_t legacyPackingNs = 0, legacyDrawingNs = 0, legacyDraws = 0, cpuParticleBytes = 0;
};

class GpuParticles final {
public:
    GpuParticles();
    ~GpuParticles();
    void bind(const CdCreateContext& context, cybercanvas::ResourceAccount account);
    bool available() const;
    bool draw(const FrameView& particles, GpuParticleParameters parameters,
              const std::array<std::array<uint32_t, 256>, 32>& palette, uint64_t paletteRevision);
    void reset();
    void measure(bool enabled);
    GpuParticleStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace fountains
