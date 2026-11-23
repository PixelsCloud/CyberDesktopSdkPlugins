#include "plugins/music-spectrum/MirrorSpectrum.h"

#include <CyberCanvas/Particles.h>
#include <CyberCanvas/Path.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr double left = 18, baseline = 125, amplitude = 52;

uint32_t alpha(uint32_t color, double intensity) {
    return (color & 0xffffff00u) | uint32_t(std::lround((color & 255u) * std::clamp(intensity, 0., 1.)));
}

double noise(uint32_t seed) {
    seed ^= seed >> 16;
    seed *= 0x7feb352du;
    seed ^= seed >> 15;
    seed *= 0x846ca68bu;
    return double(seed ^ (seed >> 16)) / 4294967296.;
}

void drawWater(cdsdk::Canvas& c, ID2D1Geometry& shape, ID2D1LinearGradientBrush& light, double time, double right) {
    D2D1::Matrix3x2F original;
    c.target->GetTransform(&original);
    // Each strip samples the same coloured silhouette. Surface slope displaces it laterally;
    // the three samples diverge with distance, softening the reflection away from contact.
    constexpr int strips = 18;
    constexpr double depth = 43, compression = .77;
    for (int i = 0; i < strips; ++i) {
        const double f = double(i) / strips;
        const double y = baseline + .8 + f * depth;
        const double ripple =
            (.20 + 4.3 * f) * (std::sin(1.51 * i - 2.8 * time) + .44 * std::sin(.67 * i + 1.7 * time));
        const double gloss = .81 * std::exp(-1.3 * f) * (.88 + .12 * std::cos(1.1 * i - 2.1 * time));
        c.clipped({left - 9, y, right - left + 18, depth / strips + .06}, [&] {
            for (int tap = -1; tap <= 1; ++tap) {
                const double smear = tap * (.32 + 4.8 * f * f);
                c.target->SetTransform(D2D1::Matrix3x2F(1, 0, 0, float(-compression), float(ripple + smear),
                                                        float(baseline * (1 + compression) + .8)) *
                                       original);
                light.SetOpacity(float(gloss * (tap == 0 ? .62 : .28)));
                c.target->FillGeometry(&shape, &light);
            }
            c.target->SetTransform(original);
        });
    }
    light.SetOpacity(1);
}

void drawCaustics(cdsdk::Canvas& c, const View& view, uint32_t low, uint32_t middle, uint32_t high, unsigned columns,
                  double right) {
    // Short highlights appear only where the corresponding height can illuminate the surface.
    for (uint32_t i = 0; i < columns * 65; ++i) {
        const double t = noise(i + 900), depth = 1 + 38 * noise(i + 3000);
        const double illuminated =
            std::clamp((amplitude * .77 * spectrumViewSample(view, t) - depth + 2.) / 4., 0., 1.);
        if (illuminated <= 0) {
            continue;
        }
        const double phase = t * 15 + depth * .8 - view.motionSeconds * 2.5;
        const double glint = std::max(0., std::sin(phase + 3 * noise(i)));
        const double x = std::lerp(left, right, t) + (.3 + depth * .085) * std::sin(phase);
        const double y = baseline + depth + .42 * std::cos(phase + t * 18);
        const double radius = .4 + depth * .07 + 1.9 * noise(i + 68);
        const auto reflected =
            depth < 18 ? cdsdk::mixColor(low, middle, depth / 18.) : cdsdk::mixColor(middle, high, (depth - 18) / 24.);
        c.line(x - radius, y, x + radius, y,
               alpha(cdsdk::mixColor(reflected, 0xffffffff, .42), illuminated * glint * .52), .52);
    }
}
}  // namespace

MirrorSpectrum::MirrorSpectrum() = default;
MirrorSpectrum::~MirrorSpectrum() = default;

void MirrorSpectrum::drawSparks(cdsdk::Canvas& canvas, const View& view, unsigned low, unsigned middle, unsigned high,
                                unsigned columns, double right) {
    const size_t count = columns * 63;
    if (sparks_.size() != count) {
        sparks_.assign(count, Spark{});
        particles_.resize(count * 2);
    }
    size_t used = 0;
    for (uint32_t i = 0; i < sparks_.size(); ++i) {
        const double t = (i + noise(i + 47)) / sparks_.size();
        const double life = .64 + .67 * noise(i + 201);
        const double cycle = view.motionSeconds / life + noise(i + 701);
        const int generation = int(cycle);
        const double age = cycle - generation;
        auto& spark = sparks_[i];
        if (spark.generation != generation) {
            spark.generation = generation;
            spark.level = spectrumViewSample(view, t);
        }
        if (spark.level <= .03) {
            continue;
        }
        const double energy = spark.level;
        const auto seed = i * 67u + uint32_t(generation) * 313u;
        const double lift = (7 + 25 * energy) * (.55 + .75 * noise(seed + 19));
        const double x = std::lerp(left, right, t) + (noise(seed + 51) - .5) * (5 + 15 * energy) * age;
        const double y = baseline - amplitude * energy - lift * age + 4.5 * age * age;
        const double brightness = std::min(1., age * 12 + .1) * (1 - age * age) * std::min(1., .18 + energy * 2.7);
        const auto color = cdsdk::mixColor(energy > .62 ? high : (energy > .30 ? middle : low), 0xffffffff,
                                           .35 + .45 * noise(seed + 5));
        const double size = (1.05 + 1.8 * noise(seed + 97)) * (1 - .42 * age);
        particles_[used++] = {.position = {x, y}, .lifetime = 1, .size = size, .color = alpha(color, brightness)};
        const double depth = (baseline - y) * .63;
        particles_[used++] = {.position = {x + (1. + depth * .055) * std::sin(depth * .57 - view.motionSeconds * 2.8),
                                           baseline + 1 + depth},
                              .lifetime = 1,
                              .size = size * .73,
                              .color = alpha(color, .32 * brightness * std::exp(-depth / 23.))};
    }
    canvas.particles(std::span(particles_).first(used));
}

void MirrorSpectrum::draw(cdsdk::Canvas& c, const View& view, const cdsdk::WidgetAppearance& style, bool cycleColors,
                          unsigned columns) {
    const double right = columns * 80. - left;
    auto low = style.accent, middle = style.secondary, high = style.foreground;
    const int phase = cycleColors ? int(std::fmod(view.motionSeconds / 10., 3.)) : 0;
    if (phase == 1) {
        low = 0xC689F5FF;
        middle = 0xF3ABE8FF;
        high = 0xFFF2E5FF;
    } else if (phase == 2) {
        low = 0x76F34BFF;
        middle = 0xB5F94DFF;
        high = 0xFF905BFF;
    }
    const D2D1_GRADIENT_STOP fillStops[]{{0, cdsdk::color(low)},
                                         {.44f, cdsdk::color(middle)},
                                         {.80f, cdsdk::color(high)},
                                         {1, cdsdk::color(cdsdk::mixColor(high, 0xFF6048FF, .68))}};
    if (view.count > 1 && std::any_of(view.levels.begin(), view.levels.begin() + view.count, [](float level) {
            return level > .001f;
        })) {
        const double pitch = (right - left) / (view.count - 1);
        cybercanvas::Path ridge(c.factory.Get());
        double lastY = baseline - amplitude * std::clamp(view.levels[0], 0.f, 1.f);
        ridge.moveTo({left, baseline}).lineTo({left, lastY});
        for (size_t i = 1; i < view.count; ++i) {
            const double x = left + i * pitch;
            const double y = baseline - amplitude * std::clamp(view.levels[i], 0.f, 1.f);
            ridge.cubicTo({x - pitch * .67, lastY}, {x - pitch * .33, y}, {x, y});
            lastY = y;
        }
        auto* geometry = ridge.lineTo({right, baseline}).close().finish().geometry(c.factory.Get());
        const auto fill = c.linearGradient({0, baseline}, {0, baseline - amplitude}, fillStops);
        const auto glowBrush = [&](uint32_t tint) {
            const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(alpha(tint, .83))},
                                             {.30f, cdsdk::color(alpha(tint, .46))},
                                             {.64f, cdsdk::color(alpha(tint, .12))},
                                             {1, cdsdk::color(alpha(tint, 0))}};
            return c.radialGradient({0, 0}, {1, 1}, stops);
        };
        const auto pool = glowBrush(low), body = glowBrush(middle), crest = glowBrush(high);
        const auto glow = [&](ID2D1RadialGradientBrush* brush, double x, double y, float rx, float ry, float opacity) {
            const D2D1_ELLIPSE area{{float(x), float(y)}, rx, ry};
            brush->SetCenter(area.point);
            brush->SetRadiusX(rx);
            brush->SetRadiusY(ry);
            brush->SetOpacity(opacity);
            c.target->FillEllipse(area, brush);
        };
        for (size_t i = 0; i < view.count; ++i) {
            const auto level = std::clamp(view.levels[i], 0.f, 1.f);
            if (level < .025f) {
                continue;
            }
            const double x = left + i * pitch;
            if (i % 2 == 0) {
                glow(pool.Get(), x, baseline + 1, 10 + 21 * level, 3 + 11 * level, .20f + .50f * level);
            }
            glow(level > .68f   ? crest.Get()
                 : level > .33f ? body.Get()
                                : pool.Get(),
                 x, baseline - amplitude * level, 5 + 11 * level, 4 + 11 * level, .24f + .65f * level);
        }
        drawWater(c, *geometry, *fill.Get(), view.motionSeconds, right);
        drawCaustics(c, view, low, middle, high, columns, right);
        c.target->FillGeometry(geometry, fill.Get());
    }
    c.line(left - 3, baseline, right + 3, baseline, 0xBCC7CB8F, .6);
    const unsigned dots = 32 * columns;
    for (unsigned i = 0; i < dots; ++i) {
        const double t = double(i) / (dots - 1);
        const double x = std::lerp(left, right, t);
        const double peak = amplitude * std::clamp(spectrumViewSample(view, t, true), 0., 1.);
        if (peak > .6) {
            c.box(x - .5, baseline - peak - 1.9, 1., 1., .45, 0xF0F4F2E8);
        }
    }
    drawSparks(c, view, low, middle, high, columns, right);
}
}  // namespace musicspectrum
