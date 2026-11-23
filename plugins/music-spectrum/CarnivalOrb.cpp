#include "plugins/music-spectrum/CarnivalOrb.h"

#include <CyberCanvas/Image.h>
#include <CyberCanvas/Particles.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr int kColors = 64, kStrands = 18, kSteps = 28;
constexpr double kTurn = 2 * std::numbers::pi;
constexpr std::array<uint32_t, 8> kSpectrum{0xFF2178FF, 0xFF6028FF, 0xFFE72AFF, 0xA0FF21FF,
                                            0x20FFD4FF, 0x288DFFFF, 0x8351FFFF, 0xFF409EFF};

double fract(double v) {
    return v - std::floor(v);
}

uint32_t pigment(double hue) {
    const double t = fract(hue) * kSpectrum.size();
    const auto i = size_t(t);
    return cdsdk::mixColor(kSpectrum[i], kSpectrum[(i + 1) % kSpectrum.size()], t - i);
}

// A compact atlas combines an elongated hot core and its softer colored halo.
// All animation frames and widget instances reuse the same immutable pixels.
const cybercanvas::ImageData& sparks() {
    static const auto atlas = [] {
        constexpr int size = 32, width = size * kColors;
        std::vector<uint8_t> pixels(width * size * 4);
        for (int cell = 0; cell < kColors; ++cell) {
            const auto tint = pigment(double(cell) / kColors);
            for (int y = 0; y < size; ++y) {
                for (int x = 0; x < size; ++x) {
                    const double dx = (2. * x + 1) / size - 1, dy = (2. * y + 1) / size - 1;
                    const double core = std::exp(-10 * dx * dx - 30 * dy * dy);
                    const double glow = std::max(0., std::exp(-3.4 * (dx * dx + dy * dy)) - .035);
                    const double alpha = std::min(1., core * .94 + glow * .42);
                    const auto rgb = cdsdk::mixColor(tint, 0xFFF7DFFF, .58 * core * core);
                    const int i = 4 * (y * width + cell * size + x);
                    pixels[i] = uint8_t(((rgb >> 8) & 255) * alpha);
                    pixels[i + 1] = uint8_t(((rgb >> 16) & 255) * alpha);
                    pixels[i + 2] = uint8_t((rgb >> 24) * alpha);
                    pixels[i + 3] = uint8_t(255 * alpha);
                }
            }
        }
        return cybercanvas::ImageData::fromPremultipliedBgra(width, size, std::move(pixels));
    }();
    return *atlas;
}

void haze(cdsdk::Canvas& c, double x, double y, double r, uint32_t tint, double intensity) {
    const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(tint)},
                                     {.48f, cdsdk::color((tint & 0xffffff00u) | 86u)},
                                     {1, cdsdk::color(tint & 0xffffff00u)}};
    const auto brush = c.radialGradient({0, 0}, {1, 1}, stops);
    if (brush) {
        const auto center = D2D1::Point2F(float(x), float(y));
        brush->SetCenter(center);
        brush->SetRadiusX(float(r));
        brush->SetRadiusY(float(r));
        brush->SetOpacity(float(intensity));
        c.target->FillEllipse(D2D1::Ellipse(center, float(r), float(r)), brush.Get());
        brush->SetOpacity(1);
    }
}

struct Dot {
    cybercanvas::ParticleView sprite;
    double depth;
};
}  // namespace

void drawCarnivalOrb(cdsdk::Canvas& c, const View& view, const RhythmFrame* rhythm,
                     const cdsdk::WidgetAppearance& style) {
    const double t = view.motionSeconds;
    const double kick = rhythm ? rhythm->pulse[0] : 0, snare = rhythm ? rhythm->pulse[1] : 0,
                 treble = rhythm ? rhythm->pulse[2] : 0;
    const double yaw = .48 + .70 * std::sin(.52 * t), roll = .18 + .44 * std::sin(t * .69);
    const double a = std::cos(yaw), b = std::sin(yaw), cr = std::cos(roll), sr = std::sin(roll);
    const double bass = spectrumViewSample(view, .15);
    const double radius = 63. + 7. * bass + 9. * kick;
    std::array<Dot, kSteps * kStrands> dots;
    size_t used = 0;
    for (int j = 0; j < kSteps; ++j) {
        const double u = (j + .5) / kSteps;
        const double lat = (u - .5) * std::numbers::pi;
        const double ring = std::cos(lat), pole = std::sin(lat);
        for (int strand = 0; strand < kStrands; ++strand) {
            const double lon = kTurn * strand / kStrands;
            const double band = view.levels[(j * 2 + strand % 5) % 63];
            const double winding = 1.48 * std::sin(1.5 * lat + .64 * std::sin(.72 * t)) + .36 * band;
            const double theta = lon + t * 1.12 + winding + .34 * std::sin(lat * 4. - .89 * t);
            const double ct = std::cos(theta), st = std::sin(theta);
            const double ripple = 1. + .045 * band * std::sin(3 * lon + 4 * lat - t);
            const double px = pole * ripple, py = ring * ct * ripple, pz = ring * st * ripple;
            const double x = a * px + b * pz, z = a * pz - b * px;
            const double persp = 3.8 / (3.8 - z), dx = (cr * x - sr * py), dy = (sr * x + cr * py);
            const double depth = (z + 1.) * .5;
            const double wave = .5 + .5 * std::cos(2.65 * lat - 2.1 * t + .85 * std::sin(lon));
            const double light =
                std::clamp(.10 + .34 * depth + .38 * band + .33 * wave + .33 * kick * std::abs(pole), .045, 1.);
            // Colder equatorial bands spiral into the two hot pole caps.
            const double cap = pole * pole;
            const double beltHue = .87 + .18 * std::sin(lon + t * .48) + .13 * std::sin(lat * 3. + t * .71);
            const double hue = fract(beltHue + cap * (.30 + .04 * std::sin(t * .93) - beltHue) +
                                     .085 * std::sin(t * .36) + .035 * treble);
            const double size = (6.4 + 5.5 * band + 3.3 * wave + 3.4 * snare + 2.4 * cap) * persp;
            // Differentiate the twisted meridian and project its tangent to orient each trail.
            const double twist =
                2.22 * std::cos(1.5 * lat + .64 * std::sin(.72 * t)) + 1.36 * std::cos(lat * 4. - .89 * t);
            const double dY = -pole * ct - ring * st * twist;
            const double dZ = -pole * st + ring * ct * twist;
            const double tx = a * ring + b * dZ, ty = dY, tz = a * dZ - b * ring;
            const double vx = (cr * tx - sr * ty) + dx * tz / (3.8 - z);
            const double vy = (sr * tx + cr * ty) + dy * tz / (3.8 - z);
            auto& dot = dots[used++];
            dot.depth = z;
            dot.sprite = {.position = {160 + radius * persp * dx, 100 + radius * persp * dy},
                          .age = hue,
                          .lifetime = 1,
                          .size = size,
                          .color = 0xffffff00u | uint32_t(255 * light),
                          .rotation = std::atan2(vy, vx) * 360 / kTurn};
        }
    }
    // The two converging poles carry a wider pool of light beneath the sparks.
    for (int sign : {-1, 1}) {
        const double scale = radius * 3.8 / (3.8 + sign * b);
        const double x = 160 + cr * a * scale * sign, y = 100 + sr * a * scale * sign;
        haze(c, x, y, 19 + 17 * kick, sign < 0 ? style.accent : style.secondary, .20 + .34 * bass + .40 * kick);
        haze(c, x, y, 68 + 17 * kick, sign < 0 ? style.accent : style.secondary, .20 + .28 * bass + .19 * kick);
    }
    std::sort(dots.begin(), dots.end(), [](const Dot& left, const Dot& right) {
        return left.depth < right.depth;
    });
    std::array<cybercanvas::ParticleView, kStrands * kSteps> sprites;
    for (size_t i = 0; i < used; ++i) {
        sprites[i] = dots[i].sprite;
    }
    c.particles(sprites, &sparks(), kColors);
}
}  // namespace musicspectrum
