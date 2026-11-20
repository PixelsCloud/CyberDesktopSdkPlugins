#include <algorithm>
#include <cmath>

#include "plugins/common/CircularSpectrum.h"
#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {
void Spectrum::feed(const float* data, uint32_t size) {
    input.fill(0);
    if (!data || !size)
        return;
    for (size_t i = 0; i < count; ++i) {
        const double position = double(i) * (size - 1) / (count - 1);
        const size_t a = std::min(size_t(position), size_t(size - 1)), b = std::min(a + 1, size_t(size - 1));
        const float low = std::isfinite(data[a]) ? std::clamp(data[a], 0.f, 1.f) : 0;
        const float high = std::isfinite(data[b]) ? std::clamp(data[b], 0.f, 1.f) : 0;
        input[i] = std::lerp(low, high, float(position - a));
    }
}

bool Spectrum::advance(float seconds, bool stale, double gain, double releaseMs, PeakMotion motion) {
    seconds = std::clamp(seconds, 0.f, .25f);
    const bool responsive = motion == PeakMotion::ResponsiveRing;
    const float peakHold = responsive ? .028f : (motion == PeakMotion::FastBall ? .04f : .18f);
    const float peakFall = (responsive ? 3.4f : (motion == PeakMotion::FastBall ? 1.08f : .9f)) *
                           float(160. / std::clamp(releaseMs, 40., 600.));
    const float decay = responsive ? float(std::exp(-seconds / (.00042 * std::clamp(releaseMs, 40., 600.)))) : 0.f;
    bool changed = false;
    for (size_t i = 0; i < count; ++i) {
        const auto drive = stale ? 0.f : float(input[i] * gain);
        const auto target = responsive ? std::pow(std::clamp(drive / (.7f + .48f * drive), 0.f, 1.f), .66f)
                                       : std::pow(std::clamp(drive, 0.f, 1.f), .72f);
        level[i] = target < level[i] ? std::lerp(target, level[i], decay) : target;
        if (level[i] < .0005f)
            level[i] = 0;
        if (level[i] >= peak[i]) {
            peak[i] = level[i];
            hold[i] = peakHold;
        } else if (hold[i] > 0)
            hold[i] = std::max(0.f, hold[i] - seconds);
        else
            peak[i] = std::max(level[i], peak[i] - seconds * peakFall);
        if (peak[i] < .0005f)
            peak[i] = 0;
        changed |= std::abs(level[i] - publishedLevel[i]) > .00005f || std::abs(peak[i] - publishedPeak[i]) > .00005f;
    }
    // Accumulate changes since the previous notification, including slow fades.
    if (changed) {
        publishedLevel = level;
        publishedPeak = peak;
    }
    return changed;
}

float Spectrum::sample(double position, bool peaks) const {
    const auto& values = peaks ? peak : level;
    position = std::clamp(position, 0.0, double(count - 1));
    const auto a = size_t(position), b = std::min(a + 1, count - 1);
    return std::lerp(values[a], values[b], float(position - a));
}

double Spectrum::circularSample(size_t index, size_t bars, bool peaks) const {
    return circularSpectrumBar(index, bars, [&](size_t column, size_t columns) {
        const double position = columns > 1 ? double(column) * (count - 1) / (columns - 1) : 0.;
        return double(sample(position, peaks));
    });
}

float Spectrum::range(double first, double last, bool peaks) const {
    first = std::clamp(first, 0.0, double(count - 1));
    last = std::clamp(last, first, double(count - 1));
    float value = std::max(sample(first, peaks), sample(last, peaks));
    const auto& values = peaks ? peak : level;
    for (int i = int(std::ceil(first)); i <= int(std::floor(last)); ++i)
        value = std::max(value, values[size_t(i)]);
    return value;
}
}  // namespace widgetplugin
