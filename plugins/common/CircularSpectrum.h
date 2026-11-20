#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace widgetplugin {

// The visible bars on the main arc still span the entire frequency range.
// Reserve the final few bars for an eased return from treble to bass.
template <class Sample>
double circularSpectrumBar(std::size_t index, std::size_t count, Sample sample) {
    if (count < 3) {
        return sample(0, 1);
    }
    const auto returnCount = std::clamp((count + 7) / 8, std::size_t(2), count - 1);
    const auto mainCount = count - returnCount;
    if (index < mainCount) {
        return sample(index, mainCount);
    }
    const double t = double(std::min(index, count - 1) - mainCount + 1) / returnCount;
    return std::lerp(sample(mainCount - 1, mainCount), sample(0, mainCount), t * t * (3 - 2 * t));
}

}  // namespace widgetplugin
