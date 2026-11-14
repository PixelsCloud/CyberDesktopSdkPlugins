#pragma once

#include <CyberCanvas/Types.h>

#include <array>
#include <cstddef>

namespace musicspectrum {
enum class Kind;

struct BandPose {
    cybercanvas::Point origin{}, normal{};
    double rest = 0, amplitude = 0, width = 0;
    bool centered = false;
    bool peaks = true;
};

struct Pattern {
    std::array<BandPose, 128> bars{};
    std::array<cybercanvas::Point, 241> guide{};
    size_t count = 0, guideCount = 0;
};

const Pattern& pattern(Kind kind, bool compact = false);
Pattern makeHeartPattern();
}  // namespace musicspectrum
