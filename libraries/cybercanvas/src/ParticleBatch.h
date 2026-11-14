#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace cybercanvas {
class Canvas;
class ImageData;
struct ParticleView;

struct ParticleBatchStats {
    uint64_t atlasBuilds = 0, fallbacks = 0, culled = 0, atlasBytes = 0, scratchBytes = 0;
};

// Private Canvas-owned, render-thread cache. No simulation or worker ownership.
class ParticleBatch final {
public:
    ParticleBatch();
    ~ParticleBatch();
    ParticleBatchStats draw(Canvas& canvas, std::span<const ParticleView> particles, const ImageData* atlas,
                            uint32_t cells);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cybercanvas
