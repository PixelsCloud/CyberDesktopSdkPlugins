#include "plugins/music-spectrum/NeonEars.h"

#include <CyberCanvas/Image.h>
#include <CyberCanvas/Native.h>
#include <CyberCanvas/Path.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/PluginApi.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/SpectrumMotion.h"
#include "plugins/music-spectrum/View.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace musicspectrum {
namespace {
using cybercanvas::ImageData;
constexpr size_t kSamples = 120;
constexpr double kPi = std::numbers::pi;

const std::shared_ptr<const ImageData>& portrait() {
    static const auto image = []() -> std::shared_ptr<const ImageData> {
        // Embedded pre-sized BGRA avoids file I/O and a decoder on the render thread.
        const auto module = reinterpret_cast<HMODULE>(&__ImageBase);
        const auto res = FindResourceW(module, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
        constexpr unsigned bytes = 256 * 256 * 4;
        if (!res || SizeofResource(module, res) != bytes) {
            return {};
        }
        const auto* data = static_cast<const uint8_t*>(LockResource(LoadResource(module, res)));
        return data ? ImageData::fromPremultipliedBgra(256, 256, std::vector<uint8_t>(data, data + bytes)) : nullptr;
    }();
    return image;
}

struct Ray {
    double x, y, angle;
};

const auto& directions() {
    static const auto rays = [] {
        std::array<Ray, kSamples> result{};
        for (size_t i = 0; i < kSamples; ++i) {
            const double a = 2 * kPi * i / kSamples;
            result[i] = {std::sin(a), -std::cos(a), std::min(a, 2 * kPi - a)};
        }
        return result;
    }();
    return rays;
}

double bell(double angle, double center, double width) {
    const double x = (angle - center) / width;
    return std::exp(-.5 * x * x);
}

double registerLevel(const View& view, size_t first, size_t last) {
    double sum = 0, peak = 0;
    for (size_t i = first; i <= last; ++i) {
        sum += view.levels[i];
        peak = std::max(peak, double(view.levels[i]));
    }
    return .55 * sum / (last - first + 1) + .45 * peak;
}
}  // namespace

struct NeonEars::Material {
    cybercanvas::ComPtr<ID2D1Factory> factory;
    cybercanvas::ComPtr<ID2D1EllipseGeometry> circle;
    cybercanvas::ComPtr<ID2D1RoundedRectangleGeometry> backdrop;
    double corner = -1;
};

NeonEars::NeonEars() : material_(std::make_unique<Material>()) {}

NeonEars::~NeonEars() = default;

bool NeonEars::receiveCover(const CdMediaInfo& media) {
    const std::string_view source = media.source_id ? media.source_id : "", title = media.title ? media.title : "";
    const bool same = source == source_ && title == title_ && generation_ == media.cover_generation;
    if (same && (cover_ || !media.cover_rgba)) {
        return false;
    }
    source_ = source;
    title_ = title;
    generation_ = media.cover_generation;
    const auto w = media.cover_width, h = media.cover_height;
    if (source.empty() || !media.cover_rgba || !w || !h || w > 256 || h > 256 || media.cover_stride < w * 4) {
        return bool(std::exchange(cover_, {}));
    }
    std::vector<uint8_t> pixels(size_t(w) * h * 4);
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            const auto* src = media.cover_rgba + size_t(y) * media.cover_stride + 4 * x;
            auto* dst = pixels.data() + (size_t(y) * w + x) * 4;
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            dst[3] = src[3];
        }
    }
    cover_ = ImageData::fromPremultipliedBgra(w, h, std::move(pixels));
    return true;
}

void NeonEars::draw(cdsdk::Canvas& c, const View& view, const RhythmFrame* rhythm, const cdsdk::WidgetAppearance& style,
                    SpectrumMotion& motion) {
    const auto image = cover_ ? cover_ : portrait();
    if (material_->factory.Get() != c.factory.Get()) {
        material_->factory = c.factory;
        material_->backdrop.Reset();
        cdsdk::require(
            c.factory->CreateEllipseGeometry(D2D1::Ellipse({0, 0}, 1, 1), material_->circle.ReleaseAndGetAddressOf()));
    }
    if (!material_->backdrop || material_->corner != style.radius) {
        cdsdk::require(c.factory->CreateRoundedRectangleGeometry(
            D2D1::RoundedRect({6, 6, 314, 194}, float(style.radius), float(style.radius)),
            material_->backdrop.ReleaseAndGetAddressOf()));
        material_->corner = style.radius;
    }
    const double bass = registerLevel(view, 0, 17), mid = registerLevel(view, 18, 39),
                 high = registerLevel(view, 40, 62);
    const double hit = rhythm ? rhythm->pulse[0] : 0, snare = rhythm ? rhythm->pulse[1] : 0;
    const double drive = std::clamp(.63 * bass * bass + .82 * hit + .22 * mid, 0., 1.);
    const double beat = std::min(1., hit + .24 * bass);
    const float cx = 160, cy = 105;
    const double radius = 42 + 6 * beat;
    if (style.background && image) {
        c.masked(material_->backdrop.Get(), [&] {
            const double zoom = 1.04 + .065 * beat;
            c.image(*image, CdRect{160 - 154 * zoom, 100 - 94 * zoom, 308 * zoom, 188 * zoom},
                    {.fit = cybercanvas::ImageFit::Cover, .opacity = .23 + .16 * drive, .clip = false});
        });
    }
    const auto& rays = directions();
    std::array<double, kSamples> outer{}, inner{};
    const double time = view.motionSeconds;
    const double age = rhythm ? double(rhythm->age[0]) : 10.;
    const double afterbeat = rhythm ? rhythm->strength[0] * std::exp(-4.7 * age) * std::sin(17. * age) : 0.;
    std::array<SparkSite, kSamples> sites{};
    const double earAngle = 1.38 - .58 * beat - .18 * bass + .10 * mid;
    for (size_t i = 0; i < kSamples; ++i) {
        const double a = rays[i].angle;
        const double side = rays[i].x;
        const double sway = .19 * side * std::sin(time * 2.1) + .12 * std::sin(time * 3.3 - a * 2);
        const double ear = bell(a, earAngle + sway * drive + .24 * afterbeat, .21 + .13 * mid);
        const double flank = bell(a, 1.65 + .19 * snare, .24);
        const double lower = bell(a, 2.39, .19);
        const double detail = spectrumViewSample(view, a / kPi);
        const double ripple = (.5 + .5 * std::sin(a * 5.2 - 6.3 * time + side * 1.8)) * (5 * mid + 6 * high) +
                              5 * afterbeat * std::sin(4 * a - 9 * age);
        const double extension =
            ripple + drive * (71 * ear + 12 * flank) + mid * (25 * flank + 4 * lower) + 5 * high * lower;
        inner[i] = radius + .8 + extension * (.42 + .38 * (1 - hit)) + 2.8 * detail;
        outer[i] = std::max(inner[i] + 1., radius + 2.1 + extension + 2.9 * detail);
        const double r = outer[i];
        sites[i] = {{cx + (r + .28 * std::max(0., r - radius)) * rays[i].x, cy + r * rays[i].y},
                    detail * .34 + ear * drive * .80 + flank * mid * .5};
    }
    // The inner edge follows more slowly in amplitude. The area between the
    // two contours becomes a broad colored ribbon on attacks and a fine rim at rest.
    const auto contour = [&](double mix, double halo, uint32_t color) {
        cybercanvas::Path path(c.factory.Get());
        for (size_t i = 0; i < kSamples; ++i) {
            const double r = std::lerp(inner[i], outer[i], mix) + halo;
            const cybercanvas::Point point{cx + (r + .28 * std::max(0., r - radius)) * rays[i].x, cy + r * rays[i].y};
            if (!i) {
                path.moveTo(point);
            } else {
                path.lineTo(point);
            }
        }
        path.close().finish();
        c.fill(path, color);
    };
    const auto edges = std::span(sites);
    motion.sparks(c, 0, edges.first(kSamples / 2), style.accent, -33, drive + high * .40);
    motion.sparks(c, 1, edges.last(kSamples / 2), style.foreground, -147, drive + mid * .32);
    contour(1, 3.0, (style.foreground & 0xFFFFFF00u) | 0x18u);
    contour(1, 1.4, (style.foreground & 0xFFFFFF00u) | 0x38u);
    constexpr int bands = 12;
    for (int i = bands; i >= 0; --i) {
        const double t = double(i) / bands;
        const auto ink = t < .48 ? cdsdk::mixColor(style.accent, style.secondary, t / .48)
                                 : cdsdk::mixColor(style.secondary, style.foreground, (t - .48) / .52);
        contour(t, 0, ink);
    }
    contour(0, -.85, 0x07070CFF);
    if (image) {
        c.saved([&] {
            c.translate(cx, cy);
            c.scale(radius, radius);
            c.masked(material_->circle.Get(), [&] {
                c.image(*image, CdRect{-1, -1, 2, 2}, {.fit = cybercanvas::ImageFit::Cover, .clip = false});
            });
        });
    }
    c.oval(cx, cy, radius + .25, radius + .25, 0xF3EBF475, .56);
}
}  // namespace musicspectrum
