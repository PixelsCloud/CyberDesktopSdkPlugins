#include "plugins/music-spectrum/RhythmPainter.h"

#include <CyberCanvas/Native.h>
#include <CyberCanvas/Path.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>

#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
uint32_t tint(uint32_t first, uint32_t second, double amount) {
    return cdsdk::mixColor(first, second, std::clamp(amount, 0., 1.));
}
}  // namespace

struct RhythmPainter::Impl {
    cybercanvas::ComPtr<ID2D1Factory> factory;
    cybercanvas::ComPtr<ID2D1RectangleGeometry> face;
    cybercanvas::ComPtr<ID2D1PathGeometry> diamond;
    void prepare(cdsdk::Canvas& canvas);
};

void RhythmPainter::Impl::prepare(cdsdk::Canvas& canvas) {
    if (factory.Get() == canvas.factory.Get()) {
        return;
    }
    cybercanvas::ComPtr<ID2D1RectangleGeometry> rectangle;
    cdsdk::require(canvas.factory->CreateRectangleGeometry(D2D1::RectF(0, 0, 1, 1), &rectangle));
    cybercanvas::Path path(canvas.factory.Get());
    path.moveTo({0, -1}).lineTo({1, 0}).lineTo({0, 1}).lineTo({-1, 0}).close().finish();
    diamond = path.geometry(canvas.factory.Get());
    face = std::move(rectangle);
    factory = canvas.factory;
}

RhythmPainter::RhythmPainter() : impl_(std::make_unique<Impl>()) {}

RhythmPainter::~RhythmPainter() = default;

void RhythmPainter::draw(cdsdk::Canvas& canvas, Kind kind, const RhythmFrame& frame,
                         const cdsdk::WidgetAppearance& style, double unit, double ox, double oy, bool compact,
                         double plotWidth) {
    auto& p = *impl_;
    if (kind == Kind::Flaps || kind == Kind::Trail) {
        p.prepare(canvas);
    }
    const auto base = tint(style.surface, style.accent, .09);
    const auto track = tint(style.surface, style.secondary, .22);
    canvas.saved([&] {
        D2D1::Matrix3x2F original;
        canvas.target->GetTransform(&original);
        const auto transform = D2D1::Matrix3x2F(float(unit), 0, 0, float(unit), float(ox), float(oy)) * original;
        canvas.target->SetTransform(transform);
        const double low = frame.pulse[0], mid = frame.pulse[1], high = frame.pulse[2];
        if (kind == Kind::Drum) {
            const double radius = 28 + 11 * low;
            canvas.oval(80, 103, 54, 54, track, .65);
            const double age = frame.age[0];
            if (frame.strength[0] > 0 && age < .4) {
                const double ring = 35 + 22 * age / .4;
                canvas.oval(80, 103, ring, ring, tint(style.accent, style.surface, .2 + age * 2),
                            1.2 * (1 - age / .4) + .2);
            }
            canvas.oval(80, 103, radius, radius, tint(base, style.accent, .2 + .73 * low));
            canvas.oval(80, 103, radius - 5, radius - 5, tint(track, style.surface, low * .8), .7);
            for (const double sign : {-1., 1.}) {
                const double width = 6 + 12 * mid;
                canvas.box(80 + sign * 47 - width / 2, 99 - 5 * mid, width, 8 + 10 * mid, 2,
                           tint(base, style.secondary, .2 + .8 * mid));
            }
            constexpr std::array<cybercanvas::Point, 8> directions{
                {{0, -1}, {.7071, -.7071}, {1, 0}, {.7071, .7071}, {0, 1}, {-.7071, .7071}, {-1, 0}, {-.7071, -.7071}}};
            for (const auto point : directions) {
                canvas.oval(80 + (49 + 4 * high) * point.x, 103 + (49 + 4 * high) * point.y, 1.2 + 1.2 * high,
                            1.2 + 1.2 * high, tint(base, style.foreground, .1 + .9 * high));
            }
        } else if (kind == Kind::Flaps) {
            const double baseline = compact ? 74 : 138;
            const double span = plotWidth > 0 ? plotWidth : 270;
            const double left = 160 - span / 2, right = 160 + span / 2;
            canvas.line(left, baseline + 1, right, baseline + 1, track, .7);
            static const auto weights = [] {
                std::array<double, 30> result{};
                for (size_t i = 0; i < result.size(); ++i) {
                    result[i] = .55 + .45 * std::pow(std::sin(double(i) * .6 + .9), 2);
                }
                return result;
            }();
            for (size_t i = 0; i < weights.size(); ++i) {
                const size_t channel = i < 6 ? 0 : (i < 15 ? 1 : 2);
                const double lift = frame.pulse[channel] * weights[i];
                // Spread the positions across the actual content width without
                // stretching each flap, its slant, stroke or movement envelope.
                const double cx = left + 3.5 + double(i) * (span - 9) / (weights.size() - 1);
                const double height = compact ? 4 + 42 * lift : 5 + 66 * lift;
                const double skew = (7. / 3) * lift;
                const auto color = tint(style.accent, style.secondary, double(i) / (weights.size() - 1));
                canvas.ink(tint(base, color, .25 + .75 * lift));
                canvas.target->SetTransform(
                    D2D1::Matrix3x2F(6, 0, float(skew), float(-height), float(cx - 3), float(baseline)) * transform);
                canvas.target->FillGeometry(p.face.Get(), canvas.brush.Get());
                canvas.target->SetTransform(transform);
                canvas.line(cx - 3 + skew, baseline - height, cx + 3 + skew, baseline - height,
                            tint(color, style.surface, .4), .75);
                canvas.box(cx - 8. / 3, baseline + 2, 16. / 3, 2, 1, track);
                if (lift > .35) {
                    canvas.line(cx - 4. / 3 + skew, baseline - 6 - height, cx + 4. / 3 + skew, baseline - 6 - height,
                                tint(color, style.surface, .18), .8);
                }
            }
        } else if (kind == Kind::Pads) {
            constexpr std::array<size_t, 9> assignment{2, 1, 2, 1, 0, 1, 2, 1, 2};
            static const auto weights = [] {
                std::array<double, 9> result{};
                for (size_t i = 0; i < result.size(); ++i) {
                    result[i] = i == 4 ? 1 : .55 + .45 * std::pow(std::sin(double(i) * 2.1 + .8), 2);
                }
                return result;
            }();
            const std::array colors{style.accent, style.secondary, style.foreground};
            for (size_t i = 0; i < assignment.size(); ++i) {
                const auto channel = assignment[i];
                const double value = frame.pulse[channel] * weights[i];
                const double cx = 44 + double(i % 3) * 36, cy = 64 + double(i / 3) * 36;
                const double radius = 10 + 4 * value;
                const auto fill = tint(base, colors[channel], .08 + .88 * value);
                canvas.box(cx - radius, cy - radius, 2 * radius, 2 * radius, 3 + value, fill);
                if (value > .4) {
                    canvas.strokeBox({cx - radius - 2, cy - radius - 2, 2 * radius + 4, 2 * radius + 4}, 5,
                                     tint(colors[channel], style.surface, .6), {.width = .65});
                }
                canvas.box(cx - 5, cy - 5, 10, 10, 1.5, tint(fill, style.surface, .24));
            }
        } else if (kind == Kind::Trail) {
            const double firstY = compact ? 25 : 58, pitchY = compact ? 25 : 43;
            const double span = plotWidth > 0 ? plotWidth : 270;
            const double left = 160 - span / 2, right = 160 + span / 2;
            const double first = left + 12, last = right - 12;
            for (size_t row = 0; row < 3; ++row) {
                const double y = firstY + double(row) * pitchY;
                canvas.line(left + 2, y, right - 2, y, track, .7);
                for (int i = 0; i < 10; ++i) {
                    canvas.oval(first + i * (last - first) / 9, y, .7, .7, track);
                }
            }
            for (size_t i = 0; i < std::min(frame.count, frame.marks.size()); ++i) {
                const auto& mark = frame.marks[i];
                if (mark.channel > 2 || mark.age < 0 || mark.age >= 2.6f) {
                    continue;
                }
                const double x = last - mark.age / 2.6 * (last - first);
                const size_t row = mark.channel == 2 ? 0 : (mark.channel == 1 ? 1 : 2);
                const double y = firstY + double(row) * pitchY;
                const auto color = row == 0 ? style.secondary : (row == 1 ? style.accent : style.foreground);
                const auto fill = tint(style.surface, color, (2.6 - mark.age) / .45);
                const double radius = (3 + 4 * mark.strength) * (1 + .35 * std::exp(-mark.age / .07));
                if (row == 2) {
                    canvas.box(x - radius, y - radius, radius * 2, radius * 2, 2.2, fill);
                } else if (row == 1) {
                    canvas.oval(x, y, radius, radius, fill);
                } else {
                    canvas.ink(fill);
                    canvas.target->SetTransform(
                        D2D1::Matrix3x2F(float(radius), 0, 0, float(radius), float(x), float(y)) * transform);
                    canvas.target->FillGeometry(p.diamond.Get(), canvas.brush.Get());
                    canvas.target->SetTransform(transform);
                }
                if (mark.age < .15f) {
                    const double ring = radius + 3 + mark.age * 12;
                    canvas.oval(x, y, ring, ring, tint(color, style.surface, .6 + mark.age * 2), .7);
                }
            }
            canvas.line(290, compact ? 12 : 39, 290, compact ? 88 : 164, track, .65);
        }
    });
}
}  // namespace musicspectrum
