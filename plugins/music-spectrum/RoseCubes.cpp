#include "plugins/music-spectrum/RoseCubes.h"

#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr int kMaxColumns = 24, kMaxRows = 14;
enum class Cue { Sparkle, Ring, Horizontal, Diagonal, Vertical, Columns, Diamond, Pillar, Rain };

struct Section {
    double start;
    Cue cue;
};

constexpr std::array<Section, 9> kShow{{{0, Cue::Sparkle},
                                        {10, Cue::Ring},
                                        {16, Cue::Horizontal},
                                        {22, Cue::Diagonal},
                                        {29, Cue::Vertical},
                                        {37, Cue::Columns},
                                        {43, Cue::Diamond},
                                        {49, Cue::Pillar},
                                        {54, Cue::Rain}}};

double noise(unsigned n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return double(n ^ (n >> 16)) / 4294967296.;
}

double fract(double v) {
    return v - std::floor(v);
}

double beam(double distance, double halfWidth) {
    const double f = std::clamp(1.12 - .75 * std::abs(distance) / halfWidth, 0., 1.);
    return f * f * (3 - 2 * f);
}

double illuminate(Cue cue, double t, int col, int row, int columns, int rows) {
    const double x = (col + .5) / columns * 2 - 1, y = (row + .5) / rows * 2 - 1;
    const unsigned index = unsigned(row * columns + col);
    switch (cue) {
        case Cue::Sparkle: {
            const double cycle = t * .96 + noise(index + 173);
            const unsigned seed = index + unsigned(std::floor(cycle)) * 379u;
            return noise(seed + 1099) < .29 ? beam(fract(cycle) - .44, .41) * (.68 + .32 * noise(seed)) : 0.;
        }
        case Cue::Ring: {
            const double r = std::lerp(std::hypot(x * 1.62, y), std::max(std::abs(x * 1.62), std::abs(y)), .5);
            return beam(r - (2.32 * fract(.08 + t * .46) - .15), .32);
        }
        case Cue::Horizontal:
            return beam(y - 1.25 * std::sin(t * 2.2), .32);
        case Cue::Diagonal:
            return beam(y + x * 1.47 - (5.5 * fract(.5 + t * .44) - 2.75), .42);
        case Cue::Vertical:
            return beam(x - 1.18 * std::sin(t * 1.82), .23);
        case Cue::Columns:
            return beam(fract((x + .2 * t) * 1.74) - .5, .29) * (.44 + .56 * beam(x - std::sin(t * 1.5), .76));
        case Cue::Diamond:
            return beam(std::abs(x * 1.57) + std::abs(y) - (2.9 * fract(.12 + t * .39)), .45);
        case Cue::Pillar:
            return beam(x, .07 + .23 * std::abs(std::sin(t * 1.22))) * beam(y, .15 + 2.2 * std::min(t, 1.));
        case Cue::Rain: {
            const double head = fract(t * (.56 + .38 * noise(col + 91)) + noise(col + 499) - y * .67);
            return beam(head - .24, .22) * (.77 + .23 * noise(col + 67));
        }
    }
    return 0.;
}

uint32_t lampColor(const cdsdk::WidgetAppearance& style, double value) {
    return value < .50 ? cdsdk::mixColor(style.accent, style.secondary, 2 * value)
                       : cdsdk::mixColor(style.secondary, style.foreground, 2 * value - 1);
}
}  // namespace

void drawRoseCubes(cdsdk::Canvas& c, const View& view, const cdsdk::WidgetAppearance& style, double width,
                   double height, int layoutRows) {
    const int columns = 8 + 4 * layoutRows, rows = 6 + 2 * layoutRows;
    const double time = std::fmod(view.motionSeconds, 60.);
    const auto next = std::upper_bound(kShow.begin(), kShow.end(), time, [](double t, const Section& section) {
        return t < section.start;
    });
    const auto& section = *std::prev(next);
    const auto& following = next == kShow.end() ? kShow.front() : *next;
    const double end = next == kShow.end() ? 60. : next->start;
    const double blend = std::clamp(1. - (end - time) / .55, 0., 1.);
    const double pitch = width / columns, step = height / rows;
    std::array<std::array<double, kMaxRows + 2>, kMaxColumns + 2> lights{};
    for (int col = 0; col < columns; ++col) {
        for (int row = 0; row < rows; ++row) {
            double value = illuminate(section.cue, time - section.start, col, row, columns, rows);
            if (blend > 0) {
                value = std::lerp(value, illuminate(following.cue, 0, col, row, columns, rows),
                                  blend * blend * (3. - 2. * blend));
            }
            const double band = spectrumViewSample(view, (col + (row + .5) / rows) / columns);
            lights[col + 1][row + 1] = std::clamp(value * (.84 + .34 * band) + band * band * .055, 0., 1.);
        }
    }

    const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(cdsdk::mixColor(style.secondary, style.foreground, .82))},
                                     {.43f, cdsdk::color((style.secondary & 0xffffff00u) | 145u)},
                                     {1, cdsdk::color(style.secondary & 0xffffff00u)}};
    const auto glow = c.radialGradient({0, 0}, {1, 1}, stops);
    D2D1::Matrix3x2F base;
    c.target->GetTransform(&base);
    // Adjacent faces share a ridge. The outside columns project deeper towards the viewer.
    for (int col = 0; col < columns; ++col) {
        const double axis = (col + .5) * 2 / columns - 1.;
        const double depth = 1. + .34 * axis * axis;
        const double split = std::clamp(.51 + .30 * axis, .15, .85);
        const double hinge = (.048 + .024 * std::abs(axis)) * step;
        const double x = col * pitch;
        for (int side = 0; side < 2; ++side) {
            const double start = side ? split * pitch : 0., w = side ? pitch - start : split * pitch;
            const float slope = float((side ? -hinge : hinge) / w + axis * .065);
            c.target->SetTransform(D2D1::Matrix3x2F(1, slope, 0, float(depth), float(x + start),
                                                    float(height * .5 * (1 - depth) + (side ? hinge : 0.))) *
                                   base);
            for (int row = 0; row < rows; ++row) {
                const double v = lights[col + 1][row + 1];
                const double bounce = .075 * (lights[col][row + 1] + lights[col + 2][row + 1] + lights[col + 1][row] +
                                              lights[col + 1][row + 2]);
                const double energy = std::min(1., v + bounce);
                const double shade = .10 + .13 * std::abs(axis) + .075 * noise(col * 37 + row) + (side ? .06 : 0.);
                const uint32_t off = cdsdk::mixColor(style.surface, style.accent, shade);
                const uint32_t face = cdsdk::mixColor(off, lampColor(style, energy), std::min(1., energy * 2.4));
                const double opacity = style.background ? .96 : std::min(1., energy * 2);
                c.rectangle({.35, row * step + .28, w - (side ? 1.05 : .55), step - .60}, face,
                            opacity * (side ? .93 : 1.));
            }
        }
    }
    c.target->SetTransform(base);
    if (glow) {
        const float rx = float(pitch * 1.48), ry = float(step * 1.48);
        glow->SetRadiusX(rx);
        glow->SetRadiusY(ry);
        for (int col = 0; col < columns; ++col) {
            const double axis = (col + .5) * 2 / columns - 1.;
            for (int row = 0; row < rows; ++row) {
                const double light = lights[col + 1][row + 1];
                if (light < .18) {
                    continue;
                }
                const auto center =
                    D2D1::Point2F(float((col + .5) * pitch),
                                  float(height * .5 + ((row + .5) * step - height * .5) * (1. + .34 * axis * axis)));
                glow->SetCenter(center);
                glow->SetOpacity(float(.63 * light * light));
                c.target->FillEllipse(D2D1::Ellipse(center, rx, ry), glow.Get());
            }
        }
        glow->SetOpacity(1);
    }
}
}  // namespace musicspectrum
