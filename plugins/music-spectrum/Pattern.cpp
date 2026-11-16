#include "plugins/music-spectrum/Pattern.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
Pattern square() {
    Pattern result;
    result.count = 48;
    for (size_t i = 0; i < result.count; ++i) {
        const double j = double(i % 12);
        auto& bar = result.bars[i];
        switch (i / 12) {
            case 0:
                bar.origin = {52 + j * 5, 67};
                bar.normal = {0, -1};
                break;
            case 1:
                bar.origin = {113, 72 + j * 5};
                bar.normal = {1, 0};
                break;
            case 2:
                bar.origin = {108 - j * 5, 133};
                bar.normal = {0, 1};
                break;
            default:
                bar.origin = {47, 128 - j * 5};
                bar.normal = {-1, 0};
                break;
        }
        bar.rest = 5;
        bar.amplitude = 23;
        bar.width = 2.8;
    }
    return result;
}

cybercanvas::Point spiralPoint(double t) {
    // Extend inward by half a turn, keeping the already extended outer arc.
    // The inner Hermite segment joins the original radial pitch smoothly.
    constexpr double pi = std::numbers::pi;
    constexpr double pitch = 41 / (1.35 * 2 * pi);
    const double phase = -pi + (pi + 2 * pi * (5. / 3)) * t;
    const double angle = -pi / 2 + phase;
    double radius = 13 + pitch * phase;
    if (phase < 0) {
        const double u = (phase + pi) / pi;
        const double u2 = u * u, u3 = u2 * u;
        radius = (2 * u3 - 3 * u2 + 1) * 5 + (u3 - 2 * u2 + u) * 3 + (-2 * u3 + 3 * u2) * 13 + (u3 - u2) * pitch * pi;
    }
    return {80 + radius * std::cos(angle), 100 + radius * std::sin(angle)};
}

Pattern spiral() {
    constexpr double lengthScale = 1.5;
    Pattern result;
    result.count = 128;
    result.guideCount = result.guide.size();
    std::array<double, 241> lengths{};
    for (size_t i = 0; i < result.guideCount; ++i) {
        result.guide[i] = spiralPoint(double(i) / (result.guideCount - 1));
        if (i) {
            const auto a = result.guide[i - 1], b = result.guide[i];
            lengths[i] = lengths[i - 1] + std::hypot(b.x - a.x, b.y - a.y);
        }
    }
    for (size_t i = 0; i < result.count; ++i) {
        // Equal arc-length spacing increases density without merging the
        // small inner bars into an unreadable solid patch.
        const double distance = lengths.back() * (double(i) + .5) / result.count;
        const auto next = size_t(std::lower_bound(lengths.begin(), lengths.end(), distance) - lengths.begin());
        const size_t previous = next - 1;
        const double t =
            (previous + (distance - lengths[previous]) / (lengths[next] - lengths[previous])) / (result.guideCount - 1);
        const auto point = spiralPoint(t), before = spiralPoint(std::max(0., t - .0001)),
                   after = spiralPoint(std::min(1., t + .0001));
        const double tx = after.x - before.x, ty = after.y - before.y;
        const double length = std::hypot(tx, ty);
        const double radius = std::hypot(point.x - 80, point.y - 100);
        const double scale = std::clamp((radius - 5) / 25, 0., 1.);
        result.bars[i] = {point,
                          {ty / length, -tx / length},
                          (2 + scale) * lengthScale,
                          (4 + 6 * scale) * lengthScale,
                          1.5 + 1.1 * std::clamp((radius - 5) / 59, 0., 1.),
                          false};
    }
    return result;
}

Pattern zigzag(bool compact) {
    constexpr double amplitudeScale = 2.;
    Pattern result;
    result.count = 48;
    result.guideCount = 5;
    const double left = compact ? 20 : 30, pitch = compact ? 70 : 65;
    const double high = compact ? 26 : 68, low = compact ? 74 : 132;
    for (size_t i = 0; i < result.guideCount; ++i) {
        result.guide[i] = {left + double(i) * pitch, i % 2 ? high : low};
    }
    for (size_t i = 0; i < result.count; ++i) {
        const auto a = result.guide[i / 12], b = result.guide[i / 12 + 1];
        const double dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
        const double t = (double(i % 12) + .5) / 12;
        const double clearance = std::min(1., std::min(t, 1 - t) * 5.5);
        result.bars[i] = {{a.x + dx * t, a.y + dy * t},
                          {-dy / length, dx / length},
                          1.5 + (compact ? 2.5 : 3) * clearance,
                          (compact ? 8 : 12) * clearance * amplitudeScale,
                          compact ? 2.2 : 2.7,
                          true};
    }
    return result;
}
}  // namespace

const Pattern& pattern(Kind kind, bool compact) {
    // Trigonometry and local geometry are computed once, never in the audio or
    // animation callbacks. Instances borrow immutable, bounded value data.
    static const auto squarePattern = square();
    static const auto spiralPattern = spiral();
    static const auto zigzagPattern = zigzag(false);
    static const auto compactZigzagPattern = zigzag(true);
    switch (kind) {
        case Kind::Heart: {
            static const auto heartPattern = makeHeartPattern();
            return heartPattern;
        }
        case Kind::Spiral:
            return spiralPattern;
        case Kind::Zigzag:
            return compact ? compactZigzagPattern : zigzagPattern;
        default:
            return squarePattern;
    }
}
}  // namespace musicspectrum
