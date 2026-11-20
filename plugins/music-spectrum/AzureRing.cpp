#include "plugins/music-spectrum/AzureRing.h"

#include <CyberCanvas/Particles.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

#include "plugins/common/GradientPalette.h"
#include "plugins/music-spectrum/Renderer.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
using cybercanvas::Point;
constexpr size_t kColumns = 48;
constexpr size_t kGrains = 44;
constexpr double kTau = 2 * std::numbers::pi;

double noise(uint32_t n) {
    n ^= n >> 16;
    n *= 0x7feb352d;
    n ^= n >> 15;
    n *= 0x846ca68b;
    n ^= n >> 16;
    return n / 4294967296.;
}

uint32_t opacity(uint32_t color, double alpha) {
    return (color & 0xffffff00u) | uint32_t(std::clamp(alpha, 0., 1.) * (color & 255u));
}

Point project(double x, double z, double height) {
    // Pitched pinhole camera. A raised point also comes closer to the lens.
    const double scale = 340 / (340 - .81 * z - .58 * height);
    return {160 + x * scale, 106 + (.58 * z - .81 * height) * scale};
}

struct Column {
    double x, z, cosine, sine, level, peak;
    uint32_t tint;
};

struct Grain {
    double across, along, phase, speed, size;
};

const auto& grains() {
    static const auto samples = [] {
        std::array<Grain, kColumns * kGrains> result{};
        for (uint32_t i = 0; i < result.size(); ++i) {
            result[i] = {2 * noise(i * 5) - 1, 2 * noise(i * 5 + 1) - 1, noise(i * 5 + 2), .35 + noise(i * 5 + 3) * .55,
                         .28 + .65 * noise(i * 5 + 4)};
        }
        return result;
    }();
    return samples;
}

void face(cdsdk::Canvas& canvas, const D2D1::Matrix3x2F& transform, Point a, Point b, Point d, uint32_t color) {
    const D2D1::Matrix3x2F basis(float(b.x - a.x), float(b.y - a.y), float(d.x - a.x), float(d.y - a.y), float(a.x),
                                 float(a.y));
    canvas.target->SetTransform(basis * transform);
    canvas.ink(color);
    canvas.target->FillRectangle(D2D1::RectF(0, 0, 1, 1), canvas.brush.Get());
}
}  // namespace

void drawAzureRing(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style,
                   std::optional<uint32_t> gradientEnd, std::optional<float> hueOffset) {
    const double time = view.motionSeconds;
    std::array<Column, kColumns> columns;
    std::array<size_t, kColumns> order;
    std::array<cybercanvas::ParticleView, kColumns * kGrains + 48> dust{};
    size_t used = 0;
    for (uint32_t i = 0; i < 48; ++i) {
        dust[used++] = {.position = {16 + 288 * noise(9 * i + 72), 16 + 168 * noise(11 * i + 83)},
                        .lifetime = 1,
                        .size = .40 + .56 * noise(i + 19),
                        .color = opacity(style.secondary, .26),
                        .id = i + 1};
    }

    const auto haloBrush = [&](uint32_t tint) {
        const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(opacity(tint, .40))},
                                         {.38f, cdsdk::color(opacity(tint, .19))},
                                         {1, cdsdk::color(opacity(tint, 0))}};
        return canvas.radialGradient({0, 0}, {1, 1}, stops);
    };
    // Fixed palette keys let the canvas reuse brushes while the gradient moves around the ring.
    std::array<decltype(haloBrush(style.accent)), 9> glows;
    for (size_t i = 0; i < (gradientEnd ? glows.size() : 1); ++i) {
        glows[i] = haloBrush(hueOffset     ? musicpalette::wheelColor(double(i) / (glows.size() - 1))
                             : gradientEnd ? spectrumGradient(style, *gradientEnd, double(i) / (glows.size() - 1))
                                           : style.accent);
    }
    double mean = 0;
    for (size_t i = 0; i < kColumns; ++i) {
        mean += view.levels[i] / double(kColumns);
    }
    const double floor = .62 * mean;
    const auto response = [floor](double v) {
        // Keep a small foot on quiet bands and leave space between the louder notes.
        const double excess = std::clamp((v - floor) / (1 - floor), 0., 1.);
        return .12 * v + .88 * excess * (1.25 - .25 * excess);
    };
    for (size_t i = 0; i < columns.size(); ++i) {
        const double angle = (double(i) + .5) * kTau / kColumns + .54 + time * .095;
        const double c = std::cos(angle), s = std::sin(angle);
        const double level = response(circularViewSample(view, i, kColumns));
        const double peak = std::clamp(circularViewSample(view, i, kColumns, true), level, 1.);
        const double x = 91 * c, z = 91 * s;
        const double turns = double(i) / kColumns + hueOffset.value_or(0);
        const double blend = hueOffset     ? turns - std::floor(turns)
                             : gradientEnd ? .5 - .5 * std::cos(i * kTau / kColumns - time * .37)
                                           : 0.;
        const auto tint = hueOffset     ? musicpalette::wheelColor(blend)
                          : gradientEnd ? spectrumGradient(style, *gradientEnd, blend)
                                        : style.accent;
        const auto& glow = glows[size_t(std::lround(blend * (glows.size() - 1)))];
        columns[i] = {x, z, c, s, level, peak, tint};
        order[i] = i;
        const Point foot = project(x, z, 0);
        const auto tip = project(x, z, 2.4 + 47 * level);
        const float rx = float((8 + 20 * level) * (1 + .19 * s));
        const D2D1_ELLIPSE halo{D2D1::Point2F(float((foot.x + tip.x) * .5), float((foot.y + tip.y) * .5)), rx,
                                rx * .72f + float(foot.y - tip.y) * .5f};
        glow->SetCenter(halo.point);
        glow->SetRadiusX(halo.radiusX);
        glow->SetRadiusY(halo.radiusY);
        canvas.target->FillEllipse(halo, glow.Get());

        for (size_t j = 0; j < kGrains; ++j) {
            const auto& sample = grains()[i * kGrains + j];
            const double life = std::fmod(time * sample.speed + sample.phase, 1.);
            const double spread = (5 + 34 * peak) * life;
            const double radial = sample.across * spread, tangent = sample.along * (4 + 7 * life);
            const Point pos =
                project(x + c * radial - s * tangent, z + s * radial + c * tangent, -life * life * (3 + 12 * peak));
            const double falloff = std::clamp((192 - pos.y) / 10., 0., 1.);
            const double energy = (.12 + 1.1 * peak) * (1 - life * life) * std::min(1., life * 15) * falloff;
            dust[used++] = {.position = pos,
                            .lifetime = 1,
                            .size = (.28 + sample.size) * (1 + .25 * s),
                            .color = opacity(j % 4 || gradientEnd ? tint : style.secondary, energy),
                            .id = 48 + i * kGrains + j + 1};
        }
    }
    canvas.particles(dust);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return columns[a].z < columns[b].z;
    });
    D2D1::Matrix3x2F transform;
    canvas.target->GetTransform(&transform);
    for (size_t index : order) {
        const auto& col = columns[index];
        const double height = 2.4 + 47 * col.level;
        const uint32_t lit = gradientEnd ? cdsdk::mixColor(col.tint, 0xFFFFFFFF, .10 + .18 * col.level)
                                         : cdsdk::mixColor(style.accent, style.secondary, .33 + .55 * col.level);
        std::array<Point, 4> base, top;
        constexpr std::array<Point, 4> corners{{{-2.5, -2.5}, {2.5, -2.5}, {2.5, 2.5}, {-2.5, 2.5}}};
        for (size_t j = 0; j < corners.size(); ++j) {
            const double x = col.x + corners[j].x * col.cosine - corners[j].y * col.sine;
            const double z = col.z + corners[j].x * col.sine + corners[j].y * col.cosine;
            base[j] = project(x, z, 0);
            top[j] = project(x, z, height);
        }
        for (size_t j = 0; j < base.size(); ++j) {
            const Point a = base[j], b = base[(j + 1) % 4], d = top[j];
            if ((b.x - a.x) * (d.y - a.y) > (b.y - a.y) * (d.x - a.x)) {
                face(canvas, transform, a, b, d, j % 2 ? lit : cdsdk::mixColor(col.tint, lit, .26));
            }
        }
        face(canvas, transform, top[0], top[1], top[3], cdsdk::mixColor(lit, 0xDDFFFFFF, .28));
    }
    canvas.target->SetTransform(transform);
}
}  // namespace musicspectrum
