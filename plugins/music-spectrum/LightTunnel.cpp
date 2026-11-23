#include "plugins/music-spectrum/LightTunnel.h"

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
using Point = cybercanvas::Point;
constexpr double kTurn = 2 * std::numbers::pi;
constexpr double kCueSeconds = 13.;

enum class Cue { BrokenFrames, Tunnel, Web, Gantry };

Point between(Point a, Point b, double t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}

uint32_t opacity(uint32_t color, double intensity) {
    return (color & 0xFFFFFF00u) | uint32_t(std::lround((color & 255u) * std::clamp(intensity, 0., 1.)));
}

void strip(cdsdk::Canvas& c, Point a, Point b, uint32_t color, double width, double light) {
    if (width > .8) {
        c.line(a.x, a.y, b.x, b.y, opacity(color, light * .06), width * 4.8);
        c.line(a.x, a.y, b.x, b.y, opacity(color, light * .15), width * 2.1);
    }
    c.line(a.x, a.y, b.x, b.y, opacity(color, light), width);
}

double noise(uint32_t seed) {
    seed ^= seed >> 16;
    seed *= 0x7feb352du;
    seed ^= seed >> 15;
    seed *= 0x846ca68bu;
    return double(seed ^ (seed >> 16)) / 4294967296.;
}

struct Scene {
    cdsdk::Canvas& c;
    const View& view;
    const cdsdk::WidgetAppearance& style;
    Point center;
    double kick, snare, treble;
    int layoutRows;
};

Point project(Point center, double radius, double angle) {
    return {center.x + 1.26 * radius * std::cos(angle), center.y + radius * std::sin(angle)};
}

void fragments(const Scene& s, double travel, double fade) {
    const unsigned count = 112 + 39 * (s.layoutRows - 2);
    for (unsigned i = 0; i < count; ++i) {
        const double angle = kTurn * noise(i * 4 + 1);
        const double z = 1. - std::fmod(noise(i * 4 + 2) + travel * .12, 1.);
        const double radius = (25. + 38. * noise(i + 823)) / (.16 + z);
        const double thickness = .45 + radius * (.018 + .064 * noise(i * 4 + 3));
        const auto tip = project(s.center, radius, angle);
        const auto tail = project(s.center, radius * (1.03 + .18 * noise(i + 325)), angle + .014);
        const double level = s.view.levels[(i * 17) % 63];
        const double intensity = fade * std::min(1., z * 9.) * std::min(1., (1. - z) * 9.);
        s.c.line(tip.x, tip.y, tail.x, tail.y, opacity(s.style.secondary, intensity * (.09 + .34 * level)), thickness);
        if (i % 3 == 0) {
            const auto edge = between(tip, tail, .35);
            strip(s.c, tip, edge, s.style.foreground, .45 + radius * .004,
                  intensity * (.25 + .44 * level + .25 * s.treble));
        }
    }
}

void drawCue(const Scene& s, Cue cue, double time, double fade) {
    const bool square = cue == Cue::BrokenFrames;
    const bool web = cue == Cue::Web;
    const bool gantry = cue == Cue::Gantry;
    const int sides = square ? 4 : 3;
    const double travel = time * (square ? .72 : .98);
    const double step = std::floor(travel);
    const double progress = travel - step;
    if (!square && !web) {
        fragments(s, travel, fade);
    }
    const double roll = square ? .33 * time : .045 * std::sin(.7 * time);
    for (int layer = 0; layer < (web ? 14 : 9); ++layer) {
        const double depth = layer + progress;
        const double radius = (web ? 4.7 : 10.) * std::exp((web ? .32 : .48) * depth);
        const auto serial = static_cast<uint32_t>(static_cast<int64_t>(step) - layer);
        const double level = s.view.levels[(serial * 11u) % 63u];
        const double light = fade * (.73 + .36 * level + .19 * s.snare) * std::min(1., depth);
        const double twist = square ? .38 * depth : web ? .66 * std::sin(.68 * time + .49 * depth) : 0.;
        const double angle = -kTurn / 4 + roll + twist;
        std::array<Point, 4> corners;
        for (int j = 0; j < sides; ++j) {
            corners[j] = project(s.center, radius, angle + j * kTurn / sides);
        }
        for (int j = 0; j < sides; ++j) {
            const auto a = corners[j], b = corners[(j + 1) % sides];
            if (gantry && j == 1) {
                continue;
            }
            if (square) {
                const double gap = .14 + .08 * std::sin(time * .73 + depth + j);
                strip(s.c, between(a, b, gap), between(a, b, .86), s.style.accent, .35 + radius * .029,
                      light * (.68 + .3 * std::cos(j * kTurn / 4 + depth)));
            } else if (web) {
                strip(s.c, a, b, s.style.accent, .32 + radius * .006, light * .80);
                const auto crossed = project(s.center, radius * 1.7, angle + (j + .75) * kTurn / sides);
                strip(s.c, a, crossed, s.style.secondary, .42, light * (.28 + .5 * s.treble));
            } else {
                // Broad dark housings and narrow inset tubes give the gate a bevel at every depth.
                const double width = .45 + radius * (gantry ? .036 : .024);
                const double trim = gantry ? .03 : .09;
                const auto start = between(a, b, trim), end = between(a, b, 1. - trim);
                s.c.line(a.x, a.y, b.x, b.y, opacity(s.style.secondary, light * .10), width * 4.);
                strip(s.c, start, end, s.style.accent, width, light);
                const auto rail = project(s.center, radius * 1.61, angle + j * kTurn / sides);
                strip(s.c, a, rail, s.style.foreground, .5 + radius * .018, light * .92);
                const auto inner = between(a, b, .12);
                const auto outer = between(s.center, inner, 1.48);
                strip(s.c, inner, outer, s.style.secondary, .3 + radius * .007, light * .55);
                if (gantry) {
                    const Point ledge{b.x + (b.x - s.center.x) * .88, b.y};
                    strip(s.c, b, ledge, s.style.secondary, width * .62, light * .77);
                    // Overhead cross braces frame the approaching A-shaped pylons.
                    if (j == 0) {
                        strip(s.c, {a.x - radius, a.y + .12 * radius}, {a.x + radius, a.y + .12 * radius},
                              s.style.foreground, width * .67, light * .66);
                    }
                }
            }
        }
    }
    if (web) {
        // Counter-sweeping laser fans cross the vanishing point at slightly
        // different depths. Each pair follows a fixed high-frequency band.
        const int pairs = 4 + 2 * s.layoutRows;
        for (int i = 0; i < pairs; ++i) {
            const double u = double(i) / pairs;
            const double sweep = .27 * std::sin(.57 * time + 4 * u);
            const double strength = fade * (.22 + .48 * s.view.levels[32 + (i * 7) % 31] + .24 * s.treble);
            for (double side : {-1., 1.}) {
                const Point core{s.center.x + side * (3. + 12. * u) * std::sin(time * .4 + 3 * u),
                                 s.center.y + 8. * std::cos(time * .6 + i)};
                const double angle = -kTurn / 4 + side * (.24 + .72 * u + sweep);
                strip(s.c, project(core, -80 - 45 * u, angle), project(core, 230, angle), s.style.accent,
                      .35 + .55 * (1 - u), strength);
            }
        }
        const double flare = 2.2 + 3.6 * s.kick + 2.0 * s.treble;
        for (int ring = 5; ring >= 1; --ring) {
            s.c.oval(s.center.x, s.center.y, ring * flare * .72, ring * flare * 1.45,
                     opacity(s.style.foreground, fade * (ring == 1 ? .98 : .15)));
        }
    }
}
}  // namespace

void drawLightTunnel(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm,
                     const cdsdk::WidgetAppearance& style, int layoutRows) {
    const double time = view.motionSeconds;
    const double position = time / kCueSeconds;
    const auto cue = static_cast<unsigned>(std::fmod(position, 4.));
    const double t = std::clamp((position - std::floor(position) - .92) / .08, 0., 1.);
    const double mix = t * t * (3. - 2. * t);
    const Point center{160 + 4 * std::sin(time * .34), 99 + 3 * std::sin(time * .26)};
    const Scene scene{canvas,
                      view,
                      style,
                      center,
                      rhythm ? rhythm->pulse[0] : 0.,
                      rhythm ? rhythm->pulse[1] : 0.,
                      rhythm ? rhythm->pulse[2] : 0.,
                      layoutRows};
    canvas.clipped(CdRect{11, 11, 298, 178}, [&] {
        drawCue(scene, static_cast<Cue>(cue), time, 1. - mix);
        if (mix > 0.) {
            drawCue(scene, static_cast<Cue>((cue + 1) % 4), time, mix);
        }
    });
}
}  // namespace musicspectrum
