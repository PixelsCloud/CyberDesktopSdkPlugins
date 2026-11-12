#include "plugins/widget-suite/ModernRadial.h"

#include <CyberCanvas/Image.h>
#include <CyberCanvas/Path.h>
#include <Windows.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {
namespace {
std::wstring timestamp(double seconds) {
    const auto value = int(std::clamp(seconds, 0., 359999.));
    return (value / 60 < 10 ? L"0" : L"") + std::to_wstring(value / 60) + L":" + (value % 60 < 10 ? L"0" : L"") +
           std::to_wstring(value % 60);
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, double x, double y,
           double width, double height, double size, uint32_t color, bool center = true) {
    cdsdk::label(fonts, value, size, D2D1::RectF(float(x), float(y), float(x + width), float(y + height)), color,
                 center)
        .draw(canvas);
}
}  // namespace

struct ModernRadial::Impl {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    Microsoft::WRL::ComPtr<ID2D1EllipseGeometry> mask;
    std::unique_ptr<cybercanvas::Path> progress;
    double width = 0, height = 0;
    int progressStep = -1;
    void prepare(cdsdk::Canvas&, double, double, double, double, double, int);
};

void ModernRadial::Impl::prepare(cdsdk::Canvas& canvas, double w, double h, double cx, double cy, double unit,
                                 int step) {
    if (factory.Get() != canvas.factory.Get() || width != w || height != h) {
        factory = canvas.factory;
        width = w;
        height = h;
        mask.Reset();
        progress.reset();
        progressStep = -1;
        cdsdk::require(factory->CreateEllipseGeometry(
            D2D1::Ellipse(D2D1::Point2F(float(cx), float(cy)), float(30 * unit), float(30 * unit)),
            mask.GetAddressOf()));
    }
    if (step == progressStep) {
        return;
    }
    progressStep = step;
    progress.reset();
    if (step <= 0) {
        return;
    }
    progress = std::make_unique<cybercanvas::Path>(canvas.factory.Get());
    const double radius = 35.8 * unit;
    progress->moveTo({cx, cy - radius}, false);
    // Quantize to half a degree so steady audio frames can reuse progress geometry.
    const double angle = std::numbers::pi * 2 * std::min(step, 719) / 720 - std::numbers::pi / 2;
    progress
        ->arcTo({cx + radius * std::cos(angle), cy + radius * std::sin(angle)}, {radius, radius}, 0,
                cybercanvas::ArcSweep::Clockwise,
                step > 360 ? cybercanvas::ArcSize::Large : cybercanvas::ArcSize::Small)
        .finish();
}

ModernRadial::ModernRadial() : impl_(std::make_unique<Impl>()) {}

ModernRadial::~ModernRadial() = default;

void ModernRadial::draw(cdsdk::Canvas& canvas, cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
                        const cdsdk::Settings& settings, const cdsdk::WidgetAppearance& style, const Spectrum& spectrum,
                        const Media& media, double width, double height) {
    cdsdk::widgetBackground(canvas, style, {0, 0, width, height});
    const double unit = std::min(width / 148, height / 188);
    const double cx = width / 2, cy = (height - 188 * unit) / 2 + 83 * unit;
    const bool english = settings.at("language").text == "en";
    const bool connected = !media.source.empty();
    const bool playing = connected && media.status == CD_MEDIA_PLAYING;
    const double position = mediaPosition(media, GetTickCount64());
    const double fraction = media.duration > 0 ? std::clamp(position / media.duration, 0., 1.) : 0;
    impl_->prepare(canvas, width, height, cx, cy, unit, int(std::round(fraction * 720)));
    canvas.box(cx - 32 * unit, cy - 32 * unit, 64 * unit, 64 * unit, 32 * unit, style.track);
    if (media.cover.bitmap) {
        canvas.masked(impl_->mask.Get(), [&] {
            canvas.saved([&] {
                canvas.rotate(media.recordDegrees, {cx, cy});
                canvas.image(*media.cover.bitmap, CdRect{cx - 30 * unit, cy - 30 * unit, 60 * unit, 60 * unit},
                             {.fit = cybercanvas::ImageFit::Cover, .clip = false});
            });
        });
    } else {
        controls.icons.paint(canvas, {cx - 12 * unit, cy - 12 * unit, 24 * unit, 24 * unit}, "music-2",
                             style.secondary);
    }
    canvas.brush->SetColor(cybercanvas::color(style.track));
    canvas.target->DrawEllipse(
        D2D1::Ellipse(D2D1::Point2F(float(cx), float(cy)), float(35.8 * unit), float(35.8 * unit)), canvas.brush.Get(),
        float(2.6 * unit));
    if (impl_->progress) {
        canvas.stroke(*impl_->progress, style.accent, {.width = float(2.6 * unit)});
        const double angle = fraction * std::numbers::pi * 2 - std::numbers::pi / 2;
        const double x = cx + 35.8 * unit * std::cos(angle), y = cy + 35.8 * unit * std::sin(angle);
        canvas.box(x - 2.5 * unit, y - 2.5 * unit, 5 * unit, 5 * unit, 2.5 * unit, style.surface);
        canvas.box(x - 1.8 * unit, y - 1.8 * unit, 3.6 * unit, 3.6 * unit, 1.8 * unit, style.accent);
    }
    constexpr int bars = 40;
    const auto foot = cdsdk::mixColor(style.surface, style.accent, .32);
    for (int n = 0; n < bars; ++n) {
        const double sample = double(n) * (Spectrum::count - 1) / (bars - 1);
        const double level = std::clamp(double(spectrum.sample(sample)), 0., 1.);
        const double peak = std::clamp(double(spectrum.sample(sample, true)), 0., 1.);
        const double length = (3 + 14 * level) * unit;
        canvas.saved([&] {
            canvas.rotate(n * 360. / bars, {cx, cy});
            canvas.box(cx - 1.5 * unit, cy - 45.6 * unit, 3 * unit, 2.6 * unit, 1.3 * unit, foot);
            canvas.box(cx - 1.5 * unit, cy - 47.8 * unit - length, 3 * unit, length, 1.5 * unit, style.accent);
            if (settings.at("peaks").integer && peak > .02) {
                canvas.box(cx - 1.1 * unit, cy - (51.6 + 3 + 14 * peak) * unit, 2.2 * unit, 1.6 * unit, .8 * unit,
                           style.secondary);
            }
        });
    }
    const double top = (height - 188 * unit) / 2;
    label(canvas, fonts,
          playing     ? (english ? L"Playing" : L"正在播放")
          : connected ? (english ? L"Paused" : L"已暂停")
                      : (english ? L"Audio spectrum" : L"音频频谱"),
          8 * unit, top + 3 * unit, width - 16 * unit, 16 * unit, 8.5 * unit, style.secondary);
    label(canvas, fonts, media.title.empty() ? (english ? L"No track" : L"暂无歌曲") : media.title, 10 * unit,
          top + 148 * unit, width - 20 * unit, 20 * unit, 12.5 * unit, style.foreground);
    label(canvas, fonts, connected ? timestamp(position) : L"—", 12 * unit, top + 169 * unit, 45 * unit, 14 * unit,
          8.5 * unit, style.secondary);
    label(canvas, fonts, media.duration > 0 ? timestamp(media.duration) : L"—", width - 57 * unit, top + 169 * unit,
          45 * unit, 14 * unit, 8.5 * unit, style.secondary);
}
}  // namespace widgetplugin
