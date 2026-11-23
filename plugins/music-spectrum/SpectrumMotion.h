#pragma once

#include <CyberCanvas/Types.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>

#include "plugins/music-spectrum/View.h"

namespace cdsdk {
class Canvas;
}

namespace musicspectrum {
struct SparkSite {
    cybercanvas::Point position;
    double energy;
};

class SpectrumMotion final {
public:
    SpectrumMotion();
    ~SpectrumMotion();
    const View& advance(const View& input);
    void sparks(cdsdk::Canvas& canvas, unsigned stream, std::span<const SparkSite> sites, uint32_t tint,
                double direction, double activity);

private:
    struct Stream;
    std::array<std::unique_ptr<Stream>, 2> streams_;
    View pose_;
    std::array<float, 128> velocity_{};
    double last_ = -1, delta_ = 0;
};
}  // namespace musicspectrum
