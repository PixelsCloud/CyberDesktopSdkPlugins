#include "plugins/music-spectrum/DotWave.h"

#include <CyberCanvas/Particles.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr double kRowsPerSecond = 31.;
}

DotWave::DotWave() = default;

DotWave::~DotWave() = default;

DotWave::Profile DotWave::profile(const View& view) {
    Profile result{};
    if (!view.count) {
        return result;
    }

    // Six smooth shoulders carry adjacent bass, mid and treble registers.
    // The continuous spectrum underneath keeps isolated frequencies visible
    // even between the shoulders and at both ends of the field.
    struct Ridge {
        double center, width;
        size_t low, high;
        float gain;
    };

    static constexpr std::array<Ridge, 6> ridges{{{.20, .018, 0, 14, .98f},
                                                  {.32, .022, 13, 29, 1.12f},
                                                  {.44, .021, 28, 48, 1.50f},
                                                  {.56, .019, 36, 62, 1.58f},
                                                  {.68, .023, 17, 34, 1.18f},
                                                  {.80, .018, 4, 18, 1.02f}}};
    static const auto weights = [] {
        std::array<std::array<float, 6>, kColumns> map{};
        for (size_t x = 0; x < kColumns; ++x) {
            for (size_t j = 0; j < ridges.size(); ++j) {
                const double dx = (double(x) / (kColumns - 1) - ridges[j].center) / ridges[j].width;
                map[x][j] = float(std::exp(-.5 * dx * dx));
            }
        }
        return map;
    }();
    std::array<float, 6> drive{};
    for (size_t j = 0; j < ridges.size(); ++j) {
        const auto& ridge = ridges[j];
        float sum = 0, peak = 0;
        for (size_t i = ridge.low; i <= ridge.high; ++i) {
            const float v = view.levels[i];
            peak = std::max(peak, v);
            sum += v;
        }
        const float energy = (.36f * peak + .64f * sum / float(ridge.high - ridge.low + 1)) * ridge.gain;
        // Keep soft passages nearly flat; accents cut a brighter, taller ridge.
        drive[j] = std::min(1.f, energy * energy * 1.36f);
    }
    for (size_t x = 0; x < kColumns; ++x) {
        const double u = double(x) / (kColumns - 1);
        const double fine = spectrumViewSample(view, u);
        float h = float(.075 * fine);
        for (size_t j = 0; j < drive.size(); ++j) {
            h += weights[x][j] * drive[j];
        }
        result[x] = std::min(h, 1.f);
    }
    return result;
}

bool DotWave::advance(const View& view, double seconds) {
    const auto next = profile(view);
    const double step = std::clamp(seconds, 0., .25) * kRowsPerSecond;
    const double elapsed = fraction_ + step;
    for (unsigned tick = 1; tick <= unsigned(elapsed); ++tick) {
        head_ = (head_ + kRows - 1) % kRows;
        const float mix = float(std::clamp((tick - fraction_) / step, 0., 1.));
        for (size_t col = 0; col < kColumns; ++col) {
            history_[head_][col] = std::lerp(front_[col], next[col], mix);
        }
    }
    fraction_ = elapsed - std::floor(elapsed);
    front_ = next;
    sampled_ = true;
    const bool signal = std::any_of(next.begin(), next.end(), [](float height) {
        return height > 0;
    });
    tail_ = signal ? (kRows + 1) / kRowsPerSecond : std::max(0., tail_ - step / kRowsPerSecond);
    return tail_ > 0.;
}

void DotWave::draw(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style, unsigned columns) {
    // A standalone catalog frame has no clock. Project its supplied spectrum
    // through the same geometry without writing to the live history.
    const Profile front = sampled_ ? front_ : profile(view);
    const std::array colors{style.accent, style.secondary, style.foreground};
    if (colors_ != colors) {
        colors_ = colors;
        for (size_t age = 0; age < kRows; ++age) {
            const double z = double(age) / (kRows - 1);
            const auto tint = cdsdk::mixColor(style.accent, style.secondary, z / (.72 + .28 * z));
            auto& row = palette_[age];
            for (size_t i = 0; i < row.size(); ++i) {
                row[i] = cdsdk::mixColor(tint, style.foreground, double(i) / (row.size() - 1));
            }
        }
    }
    const size_t samples = kColumns * columns / 4;
    dots_.resize(kRows * samples);
    const double width = 80. * columns;
    size_t index = 0;
    for (size_t age = kRows; age-- > 0;) {
        const double z = double(age) / (kRows - 1);
        const double depth = z / (.72 + .28 * z);
        const double halfWidth = (width / 2 - 9) * (1 - .43 * depth);
        const double center = width / 2 + 35 * depth;
        const double baseline = 172 - 130 * depth;
        const double scale = 1 - .34 * depth;
        const double fade = 1 - .74 * depth;
        const auto& palette = palette_[age];
        const auto& old = sampled_ && age ? history_[(head_ + age) % kRows] : front;
        const auto& newer = sampled_ && age ? history_[(head_ + age - 1) % kRows] : front;
        std::array<double, kColumns> heights{};
        for (size_t col = 0; col < kColumns; ++col) {
            heights[col] = std::lerp(double(front[col]), std::lerp(double(old[col]), double(newer[col]), fraction_),
                                     std::min(1., depth * 4.) * .64);
        }
        for (size_t col = 0; col < samples; ++col) {
            const double x = double(col) / (samples - 1);
            const double sample = double(col) * (kColumns - 1) / (samples - 1);
            const size_t lo = size_t(sample), hi = std::min(lo + 1, kColumns - 1);
            const double h = std::lerp(heights[lo], heights[hi], sample - lo);
            const double slope = std::abs(double(old[hi]) - old[lo]);
            const double crest = std::min(1., h * .96 + slope * 2.8);
            // Peaks and steep flanks catch light. Flat rows read as fine
            // contour lines at the front and dissolve into the distance.
            const double light = std::clamp((.32 + .67 * crest + .42 * (age == 0)) * fade, 0., 1.);
            const uint32_t ink = palette[size_t(crest * (palette.size() - 1))];
            auto& dot = dots_[index++];
            dot.position = {center + (2 * x - 1) * halfWidth, baseline - 31 * scale * h};
            dot.size = (.92 + .44 * crest + .18 * (age == 0)) * scale;
            dot.color = (ink & 0xFFFFFF00u) | uint32_t((ink & 255) * light);
            dot.lifetime = 1.;
        }
    }
    canvas.particles(dots_);
}
}  // namespace musicspectrum
