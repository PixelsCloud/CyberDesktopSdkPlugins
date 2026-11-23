#include "plugins/music-spectrum/EchoPortal.h"

#include <CyberCanvas/Path.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
using cybercanvas::Point;
constexpr double kTurn = 2 * std::numbers::pi;
constexpr int kSides = 44, kBands = 63;

uint32_t alpha(uint32_t tint, double strength) {
    return (tint & 0xffffff00u) | uint32_t((tint & 255u) * std::clamp(strength, 0., 1.));
}

double fraction(double value) {
    return value - std::floor(value);
}

Point polar(Point center, double radius, double angle) {
    return {center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)};
}

void glow(cdsdk::Canvas& c, Point center, double radius, uint32_t tint, double opacity) {
    const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(tint)},
                                     {.23f, cdsdk::color(alpha(tint, .72))},
                                     {.54f, cdsdk::color(alpha(tint, .27))},
                                     {1, cdsdk::color(alpha(tint, 0))}};
    const auto brush = c.radialGradient({0, 0}, {1, 1}, stops);
    if (!brush) {
        return;
    }
    const auto pos = D2D1::Point2F(float(center.x), float(center.y));
    brush->SetCenter(pos);
    brush->SetRadiusX(float(radius));
    brush->SetRadiusY(float(radius));
    brush->SetOpacity(float(opacity));
    c.target->FillEllipse(D2D1::Ellipse(pos, float(radius), float(radius)), brush.Get());
    brush->SetOpacity(1);
}

void stroke(cdsdk::Canvas& c, cybercanvas::Path& path, uint32_t tint, double width) {
    c.ink(tint);
    c.target->DrawGeometry(path.geometry(c.factory.Get()), c.brush.Get(), float(width));
}

void tunnel(cdsdk::Canvas& c, Point center, double time, uint32_t tint) {
    const double phase = time * .69;
    std::array<Point, kSides> previous{};
    cybercanvas::Path hoops(c.factory.Get()), rails(c.factory.Get());
    for (int layer = 0; layer < 11; ++layer) {
        const double depth = layer + fraction(phase), r = 4.1 * std::exp(.43 * depth);
        const double serial = std::floor(phase) - layer;
        for (int j = 0; j < kSides; ++j) {
            const double a = j * kTurn / kSides + .11 * std::sin(serial * .64 + time * .31);
            const double wall = r * (1. + .12 * std::sin(3 * a + serial * .57) + .048 * std::cos(5 * a - .53 * serial));
            const Point point = polar(center, wall, a);
            if (j == 0) {
                hoops.moveTo(point, false);
            } else {
                hoops.lineTo(point);
            }
            if (layer && (layer >= 5 || j % 3 == 0)) {
                rails.moveTo(previous[j], false).lineTo(point);
            }
            previous[j] = point;
        }
        hoops.close();
    }
    stroke(c, rails, alpha(tint, .13), .32);
    stroke(c, hoops, alpha(tint, .23), .54);
}

void shards(cdsdk::Canvas& c, Point center, double time, double treble, uint32_t blue) {
    for (int group = 0; group < 3; ++group) {
        cybercanvas::Path triangles(c.factory.Get());
        for (int j = 0; j < 22; ++j) {
            const int i = group * 22 + j;
            const double travel = time * (.085 + .026 * fraction(i * .718)) + fraction(i * .61803398875 + .23);
            const double z = fraction(travel);
            const double angle =
                kTurn * fraction(i * .754877666 + .38 * std::floor(travel)) + .12 * std::sin(time * .40 + i);
            const double r = 10.5 * std::exp(3.06 * z);
            const Point pos = polar(center, r, angle);
            const double sz = (.45 + 3.15 * z * z * z) * (.55 + group * .24) * (1 + .28 * treble);
            const double turn = angle + .96 * time + .41 * i;
            triangles.moveTo(polar(pos, sz * 1.45, turn))
                .lineTo(polar(pos, sz, turn + 2.15))
                .lineTo(polar(pos, sz * .87, turn + 4.05))
                .close();
            if (group == 2 && z > .42 && pos.x > 0 && pos.x < 320 && pos.y > 0 && pos.y < 200) {
                glow(c, pos, sz * (4.8 + treble * 3.), blue, .22 + .33 * treble);
            }
        }
        c.fill(triangles, alpha(blue, .26 + .32 * group));
    }
}

void ring(cdsdk::Canvas& c, const View& view, Point center, const cdsdk::WidgetAppearance& style, double kick) {
    const double r = 44.5 + 1.9 * kick, time = view.motionSeconds;
    cybercanvas::Path outer(c.factory.Get()), inner(c.factory.Get()), stitches(c.factory.Get());
    double mean = 0.;
    for (int i = 0; i < kBands; ++i) {
        mean += view.levels[i] / kBands;
    }
    for (int i = 0; i <= kBands; ++i) {
        const int n = i % kBands;
        const double level = view.levels[n], next = view.levels[(n + 1) % kBands],
                     prior = view.levels[(n + kBands - 1) % kBands];
        const double peak = std::max(0., level - (prior + next) * .5);
        const double rise = std::clamp((level - .56 * mean) / std::max(.25, 1. - .56 * mean), 0., 1.);
        const double gain = .42 + .58 * std::exp(-n / 19.);
        const double amp =
            (.5 + gain * (19 * rise * rise * rise + 29 * peak + 7 * rise * kick)) * (.78 + .22 * std::cos(n * 1.71));
        const double u = double(i) / kBands;
        const double a = -1.48 - kTurn * u * (.36 + .64 * u);
        const double wobble = .64 * std::sin(3 * a + .53 * time) + .44 * std::cos(5 * a - .74 * time);
        const Point hi = polar(center, r + wobble + amp, a);
        const Point lo = polar(center, r + wobble - .76 * amp, a + .060 * rise);
        if (!i) {
            outer.moveTo(hi, false);
            inner.moveTo(lo, false);
        } else {
            outer.lineTo(hi);
            inner.lineTo(lo);
        }
        if (i < kBands) {
            stitches.moveTo(hi, false).lineTo(lo);
        }
    }
    const uint32_t white = cdsdk::mixColor(0xFFFFFFFF, style.accent, .18);
    stroke(c, outer, alpha(style.accent, .085), 5.0);
    stroke(c, inner, alpha(style.accent, .085), 4.);
    stroke(c, outer, alpha(white, .28), 2.1);
    stroke(c, stitches, alpha(white, .84), .48);
    stroke(c, inner, alpha(white, .97), .86);
    stroke(c, outer, white, 1.);
}
}  // namespace

void drawEchoPortal(cdsdk::Canvas& c, const View& view, const RhythmFrame* rhythm,
                    const cdsdk::WidgetAppearance& style) {
    const double t = view.motionSeconds;
    const double kick = rhythm ? rhythm->pulse[0] : 0, treble = rhythm ? rhythm->pulse[2] : 0;
    const double bass = spectrumViewSample(view, .14);
    const Point center{160 + 1.4 * std::sin(.49 * t), 100 + 1.1 * std::sin(.36 * t)};
    const Point wash = polar(center, 85., .42 * t - 1.6);
    glow(c, wash, 71. + 20. * treble, style.secondary, .07 + .18 * treble);
    glow(c, center, 122 + 9 * kick, style.accent, .32 + .27 * bass);
    tunnel(c, center, t, cdsdk::mixColor(style.accent, 0xA9C6E2FF, .58));
    glow(c, center, 73 + 10 * kick, style.accent, .38 + .20 * bass);
    glow(c, center, 27. + 5. * kick, style.accent, .79);
    c.oval(center.x, center.y, 4.4 + kick, 4.4 + kick, alpha(cdsdk::mixColor(style.surface, style.accent, .38), .90));
    c.oval(center.x, center.y, 5.2 + kick, 5.2 + kick, alpha(style.accent, .88), .72);
    const Point seam = polar(center, 45., 1.55 + .05 * std::sin(t * .45));
    c.line(center.x, center.y + 6, seam.x, seam.y, alpha(style.accent, .28), .48);
    shards(c, center, t, treble, style.secondary);
    ring(c, view, center, style, kick);
}
}  // namespace musicspectrum
