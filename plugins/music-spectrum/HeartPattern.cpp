#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

#include "plugins/music-spectrum/Pattern.h"

namespace musicspectrum {
namespace {
struct HeartSample {
    cybercanvas::Point point;
    double distance = 0;
};

cybercanvas::Point heartPoint(double fraction) {
    const double angle = -std::numbers::pi / 2 + 2 * std::numbers::pi * 2.25 * fraction;
    const double radius = 5 + 54 * fraction;
    const double sine = std::sin(angle);
    const double y = 13 * std::cos(angle) - 5 * std::cos(2 * angle) - 2 * std::cos(3 * angle) - std::cos(4 * angle);
    return {sine * sine * sine * radius, (-y / 16 - .15875) * radius};
}
}  // namespace

Pattern makeHeartPattern() {
    // A temporary high-resolution table preserves the approved function and
    // gives uniform arc-length spacing. Only 128 poses and a bounded guide
    // survive initialization; no samples, trigonometry or allocation per frame.
    constexpr size_t sampleCount = 8193;
    std::vector<HeartSample> samples(sampleCount);
    double left = std::numeric_limits<double>::max(), right = -left;
    double top = left, bottom = -left;
    for (size_t i = 0; i < sampleCount; ++i) {
        auto& point = samples[i].point;
        point = heartPoint(double(i) / (sampleCount - 1));
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        top = std::min(top, point.y);
        bottom = std::max(bottom, point.y);
    }
    // Reserve more room around the guide for the longer moving bars and caps.
    const double scale = std::min(102 / (right - left), 118 / (bottom - top));
    const double cx = (left + right) / 2, cy = (top + bottom) / 2;
    for (size_t i = 0; i < sampleCount; ++i) {
        auto& point = samples[i].point;
        point = {(point.x - cx) * scale + 80, (point.y - cy) * scale + 100};
        if (i) {
            const auto previous = samples[i - 1].point;
            samples[i].distance = samples[i - 1].distance + std::hypot(point.x - previous.x, point.y - previous.y);
        }
    }
    Pattern result;
    result.count = 128;
    result.guideCount = result.guide.size();
    for (size_t i = 0; i < result.guideCount; ++i) {
        const auto index = size_t(std::lround(double(i) * (sampleCount - 1) / (result.guideCount - 1)));
        result.guide[i] = samples[index].point;
    }
    for (size_t i = 0; i < result.count; ++i) {
        const double distance = (double(i) + .5) / result.count * samples.back().distance;
        const auto after =
            std::lower_bound(samples.begin(), samples.end(), distance, [](const HeartSample& sample, double value) {
                return sample.distance < value;
            });
        const auto next = size_t(after - samples.begin()), previous = next - 1;
        const double position =
            previous + (distance - samples[previous].distance) / (samples[next].distance - samples[previous].distance);
        const double fraction = position / (sampleCount - 1);
        const auto index = std::clamp(size_t(std::lround(position)), size_t(1), sampleCount - 2);
        const auto point = samples[index].point, before = samples[index - 1].point, behind = samples[index + 1].point;
        const double tx = behind.x - before.x, ty = behind.y - before.y, length = std::hypot(tx, ty);
        const double angle = -std::numbers::pi / 2 + 2 * std::numbers::pi * 2.25 * fraction;
        const double clearance = std::pow(std::min(1., std::abs(std::sin(angle)) / .85), 1.4);
        const double envelope = .38 + .62 * std::pow(fraction, .55);
        result.bars[i] = {point,
                          {ty / length, -tx / length},
                          1.2 + .9 * clearance,
                          16.2 * envelope * clearance,
                          (1.1 + .95 * fraction) * (.65 + .35 * clearance),
                          false,
                          i % 3 == 0 && clearance > .8};
    }
    return result;
}
}  // namespace musicspectrum
