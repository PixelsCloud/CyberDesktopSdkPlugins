#include "plugins/music-spectrum/StageLights.h"

#include <CyberCanvas/Image.h>
#include <CyberCanvas/Native.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

#include "plugins/common/GradientPalette.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr double kFloor = 157;
constexpr size_t kSmallPairs = 13, kLargePairs = 21;
constexpr double kPi = std::numbers::pi;

enum class Formation {
    Halo,
    Ribbon,
    TwinSpirals,
    Wings,
    Rosette,
    CrossedBanks,
    FigureEight,
    Scallops,
    TwinIris,
    Arch,
    FallingWave
};

constexpr std::array kShow{Formation::Halo,     Formation::Ribbon,       Formation::TwinSpirals, Formation::Wings,
                           Formation::Rosette,  Formation::CrossedBanks, Formation::FigureEight, Formation::Scallops,
                           Formation::TwinIris, Formation::Arch,         Formation::FallingWave};

struct Aim {
    double x, y, angle, reach;
};

Aim formation(Formation cue, double u, double time, size_t pairs) {
    // Offset the samples by half a fixture on closed loops so seams never double up.
    const double sample = (u * (pairs - 1) + .5) / pairs;
    const double theta = kPi * (.5 + sample);
    const double wave = std::sin(time * .95 + u * 1.35);
    switch (cue) {
        case Formation::Halo: {
            const double breathe = std::sin(.71 * time);
            return {160 + (86 + 6 * breathe) * std::cos(theta), 89 + (42 + 4 * breathe) * std::sin(theta),
                    theta + .35 + .42 * breathe, .76};
        }
        case Formation::Ribbon: {
            const double phase = 2 * kPi * u - .95 * time;
            return {28 + 125 * u, 91 + 32 * std::sin(phase), -1.5 + .76 * std::cos(phase), .71};
        }
        case Formation::TwinSpirals: {
            const double a = .48 * time + (1. + 7.8 * u);
            const double radius = 7 + 48 * u;
            return {91 + radius * std::cos(a), 88 + .92 * radius * std::sin(a), a + 1.22, .28 + .27 * u};
        }
        case Formation::Wings:
            return {47 + 82 * u * u, 135 - 105 * u, -3.52 + 2.10 * u + .49 * wave, .91};
        case Formation::Rosette: {
            const double petal = .74 + .26 * std::cos(6 * theta);
            const double sway = std::sin(time * .77);
            return {160 + (105 + 5 * sway) * petal * std::cos(theta), 89 + 57 * petal * std::sin(theta),
                    theta + .55 * std::sin(6 * theta) + .19 * sway, .44 + .25 * petal};
        }
        case Formation::CrossedBanks:
            return {48 + 91 * u, 112 - 48 * u, -1.35 + .79 * u + .29 * wave, 1.};
        case Formation::FigureEight: {
            const double a = kPi * sample;
            const double height = 38 + 5 * std::sin(time * .68);
            const double dx = -111 * std::cos(a), dy = 2 * height * std::cos(2 * a);
            return {160 - 111 * std::sin(a), 91 + height * std::sin(2 * a), std::atan2(dy, dx) + .16 * wave, .44};
        }
        case Formation::Scallops: {
            const double a = kPi * u;
            return {26 + 123 * u, 99 - 41 * std::sin(a) + 17 * std::cos(3 * a + .8 * time),
                    -1.6 + 1.26 * std::cos(3 * a + .8 * time), .72};
        }
        case Formation::TwinIris: {
            const double a = 2 * kPi * sample + .38 * time;
            const double opening = .60 + .63 * std::sin(time * .67);
            return {88 + 49 * std::cos(a), 87 + 43 * std::sin(a), a + kPi - opening, .35};
        }
        case Formation::Arch: {
            const double a = kPi * (1. + .49 * u);
            return {160 + 127 * std::cos(a), 135 + 97 * std::sin(a), .50 + 1.02 * u + .36 * wave, .84};
        }
        case Formation::FallingWave: {
            const double a = 2 * kPi * u + .73 * time;
            return {77 + 39 * std::sin(a), 27 + 114 * u, .40 + .89 * std::cos(a), .85};
        }
    }
    return {};
}

std::shared_ptr<const cybercanvas::ImageData> lightTexture(bool ground) {
    const unsigned width = ground ? 128 : 192, height = ground ? 40 : 64;
    std::vector<uint8_t> pixels(width * height * 4);
    uint32_t noise = 92357;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const double u = (x + .5) / width, v = 2 * (y + .5) / height - 1;
            double intensity;
            if (ground) {
                noise = noise * 1664525u + 1013904223u;
                const double grain = double(noise >> 16) / 65535;
                const double dx = 2 * u - 1;
                intensity = std::exp(-5 * dx * dx - 5 * v * v) * (.12 + .88 * grain * grain);
            } else {
                const double core = v / (.112 + .72 * u), halo = v / (.17 + 1.28 * u);
                intensity = (.87 * std::exp(-7.0 * core * core * core * core) + .13 * std::exp(-2.2 * halo * halo)) *
                            std::pow(1 - u, 1.08);
            }
            const auto alpha = static_cast<uint8_t>(std::lround(255 * intensity));
            std::fill_n(&pixels[(size_t(y) * width + x) * 4], 4, alpha);
        }
    }
    return cybercanvas::ImageData::fromPremultipliedBgra(width, height, std::move(pixels));
}

struct Beam {
    double x, y, dx, dy, length, width, brightness;
    size_t side;
};
}  // namespace

void StageLights::draw(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm,
                       const cdsdk::WidgetAppearance& style, bool large) {
    std::array colors{style.accent, style.secondary, style.foreground};
    if (view.cycleStageColors) {
        const auto rgb = musicpalette::wheelColor(view.motionSeconds / 60.) & 0xFFFFFF00u;
        for (auto& color : colors) {
            color = rgb | (color & 255u);
        }
    }

    // The two opacity masks stay resident as the brush changes hue. A transparent
    // row between them prevents filtering the other mask at a sprite edge.
    const auto beamMask = D2D1::RectF(0, 0, 192, 64);
    const auto floorMask = D2D1::RectF(0, 65, 128, 105);
    masks_.prepare(canvas, {192, 105, 1}, 0, [](cybercanvas::Canvas& layer) {
        layer.image(*lightTexture(false), {0, 0, 192, 64}, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
        layer.image(*lightTexture(true), {0, 65, 128, 40}, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
    });
    const auto drawMask = [&](const D2D1_RECT_F& source, CdRect bounds, uint32_t tint, double opacity) {
        auto brushColor = cybercanvas::color(tint);
        brushColor.a *= float(opacity);
        canvas.brush->SetColor(brushColor);
        const auto destination = D2D1::RectF(float(bounds.x), float(bounds.y), float(bounds.x + bounds.width),
                                             float(bounds.y + bounds.height));
        canvas.target->FillOpacityMask(masks_.bitmap(), canvas.brush.Get(), D2D1_OPACITY_MASK_CONTENT_GRAPHICS,
                                       destination, source);
    };

    const double phase = rhythm ? rhythm->stagePhase : 0;
    const size_t cue = size_t(std::fmod(phase, double(kShow.size())));
    const double tween = std::clamp((phase - std::floor(phase) - .64) / .36, 0., 1.);
    const double blend = tween * tween * (3 - 2 * tween);
    const double bass = rhythm ? rhythm->pulse[0] : 0;
    const double snare = rhythm ? rhythm->pulse[1] : 0;
    const double treble = rhythm ? rhythm->pulse[2] : 0;
    const size_t pairs = large ? kLargePairs : kSmallPairs;
    std::array<Beam, kLargePairs * 2> storage;
    auto beams = std::span(storage).first(pairs * 2);
    for (size_t i = 0; i < pairs; ++i) {
        const double u = double(i) / (pairs - 1);
        const auto a = formation(kShow[cue], u, view.motionSeconds, pairs);
        const auto b = blend > 0 ? formation(kShow[(cue + 1) % kShow.size()], u, view.motionSeconds, pairs) : a;
        double level = 0;
        for (size_t band = i * view.count / pairs; band < (i + 1) * view.count / pairs; ++band) {
            level = std::max(level, double(view.levels[band]));
        }
        // Opposing beams dip through darkness as their heads reverse, avoiding
        // a visible half-turn jump when two moving directions become antipodal.
        const double kick = .095 * snare * (u - .5);
        double dx = std::cos(a.angle + kick), dy = std::sin(a.angle + kick);
        double alignment = 1.;
        if (blend > 0) {
            dx = std::lerp(dx, std::cos(b.angle + kick), blend);
            dy = std::lerp(dy, std::sin(b.angle + kick), blend);
            alignment = std::hypot(dx, dy);
            const double scale = 1. / std::max(.0001, alignment);
            dx *= scale;
            dy *= scale;
        }
        const double x = std::lerp(a.x, b.x, blend), y = std::lerp(a.y, b.y, blend);
        const double chase = .5 + .5 * std::cos(4.1 * view.motionSeconds - 5.4 * u);
        const double brightness =
            std::clamp(.12 + .73 * std::sqrt(level) + bass * .34 + chase * (.12 + treble * .5), 0., 1.);
        const double length = (175 + 70 * brightness + 23 * bass) * std::lerp(a.reach, b.reach, blend);
        for (size_t side = 0; side < 2; ++side) {
            beams[2 * i + side] = {side ? 320 - x : x,
                                   y,
                                   (side ? -1 : 1) * dx,
                                   dy,
                                   length,
                                   (9 + 11 * level + 6 * bass + 4 * chase) * (large ? .76 : 1.),
                                   brightness * alignment,
                                   side};
        }
    }
    D2D1::Matrix3x2F base;
    canvas.target->GetTransform(&base);
    const auto antialias = canvas.target->GetAntialiasMode();
    canvas.clipped(CdRect{12, 12, 296, kFloor - 12}, [&] {
        // Direct2D requires aliased bounds for FillOpacityMask. The texture supplies the smooth beam edges.
        canvas.target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        for (const auto& beam : beams) {
            const D2D1::Matrix3x2F aim(float(beam.dx), float(beam.dy), float(-beam.dy), float(beam.dx), float(beam.x),
                                       float(beam.y));
            canvas.target->SetTransform(aim * base);
            drawMask(beamMask, {0, -beam.width, beam.length, 2 * beam.width}, colors[beam.side], beam.brightness);
        }
        canvas.target->SetTransform(base);
        canvas.target->SetAntialiasMode(antialias);
        for (const auto& beam : beams) {
            const auto tint = colors[beam.side];
            const uint32_t lamp = (tint & 0xFFFFFF00u) | uint32_t((tint & 255) * (.42 + .58 * beam.brightness));
            canvas.oval(beam.x, beam.y, .55 + .91 * beam.brightness, .55 + .91 * beam.brightness, lamp);
        }
    });
    canvas.clipped(CdRect{12, kFloor - 3, 296, 33}, [&] {
        canvas.target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        for (const auto& beam : beams) {
            const double footprint = beam.dy > .08 ? (kFloor - beam.y) / beam.dy : beam.length;
            if (footprint < beam.length) {
                const double x = beam.x + beam.dx * footprint;
                const double w = 6 + footprint * .09 / std::max(.3, beam.dy);
                // Project the illuminated segment back into the rough floor. Each
                // footprint widens and loses contrast toward the viewer.
                for (unsigned j = 1; j <= 6; ++j) {
                    const double f = j / 7.;
                    const double back = f * std::min(footprint, 76.);
                    const double rx = x - beam.dx * back, ry = kFloor + .32 * beam.dy * back;
                    const double spread = w * (1 + .55 * f);
                    drawMask(floorMask, {rx - spread, ry - 2, 2 * spread, 5 + 8 * f}, colors[2],
                             .59 * beam.brightness * (1 - f) * (1 - footprint / beam.length));
                }
                drawMask(floorMask, {x - w, kFloor - 2, 2 * w, 9 + 7 * beam.dy}, colors[2],
                         beam.brightness * (1 - footprint / beam.length));
            }
            // A rough stage finish scatters a weak reflection below each head.
            const double distance = kFloor - beam.y;
            const double w = 5 + .09 * distance;
            drawMask(floorMask, {beam.x - w, kFloor + .13 * distance, 2 * w, 6 + .045 * distance}, colors[2],
                     .18 * beam.brightness);
        }
        canvas.target->SetAntialiasMode(antialias);
    });
}
}  // namespace musicspectrum
