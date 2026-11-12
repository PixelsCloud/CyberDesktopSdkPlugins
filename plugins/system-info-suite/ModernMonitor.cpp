#include "plugins/system-info-suite/ModernMonitor.h"

#include <CyberCanvas/Path.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Language.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

#include "plugins/system-info-suite/Monitor.h"

namespace monitorplugin {
namespace {
constexpr double kTop = -31.45, kBottom = 15.95, kGap = 6;

cybercanvas::Point polar(double radius, double degrees) {
    const double angle = degrees * std::numbers::pi / 180;
    return {radius * std::cos(angle), radius * std::sin(angle)};
}

std::unique_ptr<cybercanvas::Path> arc(cdsdk::Canvas& canvas, double span) {
    auto result = std::make_unique<cybercanvas::Path>(canvas.factory.Get());
    result->moveTo(polar(23.5, 150), false)
        .arcTo(polar(23.5, 150 + span), {23.5, 23.5}, 0, cybercanvas::ArcSweep::Clockwise,
               span > 180 ? cybercanvas::ArcSize::Large : cybercanvas::ArcSize::Small)
        .finish();
    return result;
}

std::array<uint32_t, 4> accents(const cdsdk::WidgetAppearance& style) {
    const auto r = style.surface >> 24, g = (style.surface >> 16) & 255, b = (style.surface >> 8) & 255;
    if (.2126 * r + .7152 * g + .0722 * b < 128) {
        return {0x8EB7FFFF, 0xC5A3FFFF, 0x73CEBCFF, 0xF0B08AFF};
    }
    if (r > b + 12) {
        return {0x547B93FF, 0x8B729BFF, 0x588A73FF, 0xB9824AFF};
    }
    return {0x386DD7FF, 0x8962CEFF, 0x268F87FF, 0xB76F49FF};
}

void inkText(cdsdk::Canvas& canvas, const std::wstring& value, cybercanvas::TextStyle font, cybercanvas::Rect area,
             uint32_t color) {
    font.align = cybercanvas::TextAlign::Center;
    font.vertical = cybercanvas::VerticalAlign::Center;
    const auto text = canvas.fitTextInk(value, font, area);
    canvas.ink(color);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(text.origin.x), float(text.origin.y)), text.layout.Get(),
                                  canvas.brush.Get());
}
}  // namespace

struct ModernMonitor::Impl {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    std::unique_ptr<cybercanvas::Path> ticks, majorTicks, track;
    std::array<std::unique_ptr<cybercanvas::Path>, 4> active;
    std::array<int, 4> steps{-1, -1, -1, -1};
    void prepare(cdsdk::Canvas&);
    void dial(cdsdk::Canvas&, int, double, uint32_t, uint32_t, uint32_t);
};

void ModernMonitor::Impl::prepare(cdsdk::Canvas& canvas) {
    if (factory.Get() == canvas.factory.Get()) {
        return;
    }
    factory = canvas.factory;
    ticks = std::make_unique<cybercanvas::Path>(factory.Get());
    majorTicks = std::make_unique<cybercanvas::Path>(factory.Get());
    for (int index = 0; index < 25; ++index) {
        auto& path = index % 4 == 0 ? *majorTicks : *ticks;
        path.moveTo(polar(index % 4 == 0 ? 27.8 : 29, 150 + index * 10), false).lineTo(polar(31, 150 + index * 10));
    }
    ticks->finish();
    majorTicks->finish();
    track = arc(canvas, 240);
    for (auto& path : active) {
        path.reset();
    }
    steps.fill(-1);
}

void ModernMonitor::Impl::dial(cdsdk::Canvas& canvas, int index, double fraction, uint32_t color, uint32_t surface,
                               uint32_t trackColor) {
    prepare(canvas);
    const auto tickColor = cdsdk::mixColor(surface, color, .36);
    canvas.stroke(*ticks, tickColor, {.width = .6, .cap = cybercanvas::LineCap::Round});
    canvas.stroke(*majorTicks, tickColor, {.width = .9, .cap = cybercanvas::LineCap::Round});
    canvas.stroke(*track, trackColor, {.width = 3.6, .cap = cybercanvas::LineCap::Round});
    const int step = int(std::round(std::clamp(fraction, 0., 1.) * 480));
    if (steps[size_t(index)] != step) {
        active[size_t(index)] = step > 0 ? arc(canvas, step * .5) : nullptr;
        steps[size_t(index)] = step;
    }
    if (active[size_t(index)]) {
        canvas.stroke(*active[size_t(index)], color, {.width = 3.6, .cap = cybercanvas::LineCap::Round});
        const auto end = polar(23.5, 150 + step * .5);
        canvas.oval(end.x, end.y, 2.6, 2.6, surface);
        canvas.oval(end.x, end.y, 2.05, 2.05, color);
    }
}

ModernMonitor::ModernMonitor() : impl_(std::make_unique<Impl>()) {}

ModernMonitor::~ModernMonitor() = default;

void ModernMonitor::draw(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, Spec spec, const Options& options,
                         Values values, double width, double height) {
    const auto& style = options.appearance;
    cdsdk::widgetBackground(canvas, style, {0, 0, width, height});
    const bool wide = spec.rows == 1;
    const int columns = wide ? 4 : 2;
    const double cw = width / columns, rh = height / (wide ? 1 : 2);
    const double unit = std::min(cw / (wide ? 77 : 74), rh / (wide ? 88 : 94));
    const auto colors = accents(style);
    const std::array<std::wstring, 4> names{L"CPU", options.language == "en" ? L"RAM" : L"内存", L"GPU",
                                            options.language == "en" ? L"CPU T" : L"温度"};
    const double numbers[]{values.cpu, values.ram, values.gpu, values.temperature};
    constexpr uint32_t bits[]{CD_SYSTEM_CPU_VALID, CD_SYSTEM_MEMORY_VALID, CD_SYSTEM_GPU_VALID,
                              CD_SYSTEM_CPU_TEMPERATURE_VALID};
    auto caption = cdsdk::textStyle(fonts, 10.5 * unit, false);
    caption.weight = cybercanvas::FontWeight::Medium;
    for (int index = 0; index < 4; ++index) {
        const auto name = cdsdk::displayText(names[size_t(index)]);
        const double captionHeight = canvas.measureTextInk(name, caption).height;
        const double groupHeight = (kBottom - kTop + kGap) * unit + captionHeight;
        const double x = (index % columns) * cw, y = (index / columns) * rh;
        const double cx = x + cw / 2, cy = y + (rh - groupHeight) / 2 - kTop * unit;
        const bool valid = (values.valid & bits[index]) && std::isfinite(numbers[index]);
        const double value = valid ? numbers[index] : 0;
        const auto color = valid ? colors[size_t(index)] : style.secondary;
        canvas.saved([&] {
            canvas.translate(cx, cy);
            canvas.scale(unit, unit);
            impl_->dial(canvas, index, valid ? value / (index == 3 ? 120 : 100) : 0, color, style.surface, style.track);
        });
        auto number = cdsdk::textStyle(fonts, 19 * unit, false);
        number.weight = cybercanvas::FontWeight::SemiBold;
        number.tabularFigures = true;
        inkText(canvas, valid ? std::to_wstring(int(std::lround(value))) : L"—", number,
                {cx - 20 * unit, cy - 12 * unit, 40 * unit, 18 * unit}, color);
        auto suffix = cdsdk::textStyle(fonts, 7.5 * unit, false);
        inkText(canvas, index == 3 ? L"°C" : L"%", suffix, {cx - 16 * unit, cy + 8 * unit, 32 * unit, 8 * unit},
                style.secondary);
        inkText(canvas, name, caption, {x + 4 * unit, cy + (kBottom + kGap) * unit, cw - 8 * unit, captionHeight},
                style.foreground);
    }
}
}  // namespace monitorplugin
