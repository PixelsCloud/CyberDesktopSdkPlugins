#include "plugins/music-spectrum/PhotonString.h"

#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>

#include "plugins/music-spectrum/SpectrumMotion.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
using cybercanvas::Point;
constexpr double kTau = 2. * std::numbers::pi;
constexpr size_t kSmallPins = 126, kMediumPins = 168, kLargePins = 210;

uint32_t opacity(uint32_t color, double amount) {
    return (color & 0xffffff00u) | uint32_t((color & 255u) * amount);
}

struct Orbit {
    double pitch;
    double rollCos;
    double rollSin;
    double bend, cosPhase, sinPhase;

    Point project(Point circle, double height = 0) const {
        const double scale = 1. / (1. - .21 * circle.y);
        const double sin2 = 2 * circle.x * circle.y, cos2 = circle.x * circle.x - circle.y * circle.y;
        const double wave = sin2 * cosPhase - cos2 * sinPhase;
        // Twist the transverse pins in opposite directions above and below the rail.
        const double x = (127. * circle.x + height * (.30 * wave + .12 * circle.y)) * scale;
        const double y = (pitch * circle.y + bend * wave - height) * scale;
        return {160. + rollCos * x - rollSin * y, 100. + rollSin * x + rollCos * y};
    }
};

Point onCircle(double angle) {
    return {std::cos(angle), std::sin(angle)};
}

struct Pin {
    Point circle;
    Point harmonic;
};

template <size_t Count>
std::span<const Pin> pinPositions() {
    static const auto positions = [] {
        std::array<Pin, Count> points{};
        for (size_t i = 0; i < points.size(); ++i) {
            points[i] = {onCircle(kTau * i / Count), onCircle(kTau * 3 * i / Count)};
        }
        return points;
    }();
    return positions;
}

void drawLight(cdsdk::Canvas& c, const Orbit& orbit, double angle, double strength, uint32_t color) {
    const auto location = onCircle(angle);
    const double proximity = (1. + location.y) * .5;
    const auto tip = orbit.project(location);
    auto prev = tip;
    for (int i = 1; i <= 10; ++i) {
        const double fade = 1. - i / 11.;
        const auto next = orbit.project(onCircle(angle - i * .023));
        c.line(prev.x, prev.y, next.x, next.y, opacity(color, fade * (.30 + .65 * strength)),
               .35 + 1.5 * fade * proximity);
        prev = next;
    }
    const double radius = 3. + proximity * proximity * 16. + strength * (4. + 24. * proximity * proximity);
    const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(color)},
                                     {.13f, cdsdk::color(opacity(color, .94))},
                                     {.29f, cdsdk::color(opacity(color, .48))},
                                     {.56f, cdsdk::color(opacity(color, .11))},
                                     {1, cdsdk::color(opacity(color, 0))}};
    const auto brush = c.radialGradient({0, 0}, {1, 1}, stops);
    const D2D1_POINT_2F center{float(tip.x), float(tip.y)};
    brush->SetCenter(center);
    brush->SetRadiusX(float(radius));
    brush->SetRadiusY(float(radius));
    c.target->FillEllipse({center, float(radius), float(radius)}, brush.Get());
}

}  // namespace

void drawPhotonString(cdsdk::Canvas& c, const View& view, const cdsdk::WidgetAppearance& style, SpectrumMotion& motion,
                      int layoutRows) {
    const double time = view.motionSeconds;
    const double bass = spectrumViewSample(view, .12), middle = spectrumViewSample(view, .40);
    const double tilt = .14 + .18 * std::sin(time * .58) + .07 * middle;
    const double wavePhase = time * 2.15;
    const Orbit orbit{15. + 8 * std::sin(time * .82) + 5 * bass,
                      std::cos(tilt),
                      std::sin(tilt),
                      3. + 8 * bass + 5 * middle,
                      std::cos(wavePhase),
                      std::sin(wavePhase)};
    const double lightAngle = .61 + time * 1.12 + .20 * std::sin(time * 1.7);
    const auto pins = layoutRows == 4   ? pinPositions<kLargePins>()
                      : layoutRows == 3 ? pinPositions<kMediumPins>()
                                        : pinPositions<kSmallPins>();
    const auto count = pins.size();
    const auto phase = onCircle(wavePhase * 1.7);
    std::array<SparkSite, kLargePins + 12> upperStorage, lowerStorage;
    auto upper = std::span(upperStorage).first(count + 12);
    auto lower = std::span(lowerStorage).first(count + 12);
    const bool nearLight = std::sin(lightAngle) >= 0;
    const double rotation = std::fmod(time * .025, 1.);
    const double strength =
        view.count ? std::min(1.f, *std::max_element(view.levels.begin(), view.levels.begin() + view.count)) : 0.;

    for (unsigned i = 0; i < 26; ++i) {
        const double z = ((i * 31) % 47) / 47.;
        const double x = 17. + std::fmod(i * 131.7 + time * (1.9 + 2.7 * z), 285.);
        const double y = 17. + std::fmod(i * 71.1 + time * (2.4 + 5.1 * z), 166.);
        c.line(x, y, x + 1. + 2. * z, y + 1. + 2.5 * z, opacity(style.secondary, .035 + .095 * z), .5 + .45 * z);
    }

    for (const bool front : {false, true}) {
        // Paint the two semicircles separately so foreground pins cross the far rail and light.
        const size_t first = front ? 0 : count / 2;
        auto next = orbit.project(pins[first].circle);
        for (size_t j = 0; j < count / 2; ++j) {
            const size_t i = first + j;
            const auto circle = pins[i].circle;
            const double proximity = (1. + circle.y) * .5;
            const auto center = next;
            next = orbit.project(pins[(i + 1) % count].circle);
            c.line(center.x, center.y, next.x, next.y, opacity(style.accent, .17 + .39 * proximity),
                   .45 + .32 * proximity);
            // A circular interpolation keeps adjacent pins continuous at the frequency wrap.
            double level = 0, peak = 0;
            if (view.count) {
                const double band = std::fmod(double(i) / count + rotation, 1.) * view.count;
                const size_t lo = size_t(band), hi = (lo + 1) % view.count;
                level = std::clamp(std::lerp(double(view.levels[lo]), double(view.levels[hi]), band - lo), 0., 1.);
                peak = std::lerp(double(view.peaks[lo]), double(view.peaks[hi]), band - lo);
            }
            const double ripple = pins[i].harmonic.y * phase.x - pins[i].harmonic.x * phase.y;
            const double height = .25 + 38. * level * (.49 + .51 * level) + level * (4.5 + 4.5 * ripple);
            const auto top = orbit.project(circle, height), bottom = orbit.project(circle, -height);
            upper[i] = {top, level};
            lower[i] = {bottom, level};
            const double radius = (.44 + 1.76 * level) * (.54 + .96 * proximity);
            const auto ink = cdsdk::mixColor(style.secondary, style.accent, proximity);
            c.line(top.x, top.y, bottom.x, bottom.y, opacity(ink, .22 + .48 * proximity), .44 + .30 * proximity);
            const auto bead =
                opacity(cdsdk::mixColor(ink, style.foreground, .24 + .65 * proximity), .35 + .65 * proximity);
            c.oval(top.x, top.y, radius, radius, bead);
            if (i % 3 == 0 && peak > level + .08) {
                const double peakHeight = .25 + 43. * peak * (.49 + .51 * peak);
                const auto mote = orbit.project(circle, i % 2 ? peakHeight : -peakHeight);
                c.oval(mote.x, mote.y, .63, .63, opacity(ink, .22 + .28 * proximity));
            }
            if (level > .014) {
                c.oval(bottom.x, bottom.y, radius, radius, bead);
            }
        }
        if (front == nearLight) {
            drawLight(c, orbit, lightAngle, strength, style.foreground);
        }
    }
    for (size_t j = count; j < upper.size(); ++j) {
        const auto tip = orbit.project(onCircle(lightAngle - (j - count) * .018));
        upper[j] = {tip, strength};
        lower[j] = {tip, strength * .87};
    }
    motion.sparks(c, 0, upper, style.foreground, -74, strength);
    motion.sparks(c, 1, lower, style.accent, 111, strength * .79);
}
}  // namespace musicspectrum
