#include "plugins/productivity-suite/ModernTimer.h"

#include <CyberCanvas/DesktopWidgets.h>
#include <CyberCanvas/Path.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Language.h>
#include <sdk/Typography.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <tuple>

#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
namespace {
using cybercanvas::Rect;

double brightness(uint32_t color) {
    return .2126 * (color >> 24) + .7152 * ((color >> 16) & 255) + .0722 * ((color >> 8) & 255);
}

cybercanvas::Point dialPoint(Rect dial, double degrees, double inset = 0) {
    const double angle = degrees * std::numbers::pi / 180;
    const double radius = dial.width / 2 - inset;
    return {dial.x + dial.width / 2 + std::cos(angle) * radius, dial.y + dial.height / 2 + std::sin(angle) * radius};
}

void text(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, double size, Rect area,
          uint32_t color, bool centered = true, bool bold = false) {
    auto style = cdsdk::textStyle(fonts, size, centered);
    if (bold) {
        style.weight = cybercanvas::FontWeight::SemiBold;
    }
    cybercanvas::Label label{area, cdsdk::displayText(value), style, color};
    label.fit = true;
    label.minimumSize = 8;
    label.draw(canvas);
}
}  // namespace

ModernTimerLayout modernTimerLayout(double width, double height) {
    ModernTimerLayout result;
    const double s = std::clamp(std::min(width / 148, height / 188), .5, 2.);
    result.scale = s;
    result.titleIcon = {12 * s, 10 * s, 15 * s, 19 * s};
    result.title = {33 * s, 10 * s, width - 45 * s, 19 * s};
    const double diameter = std::max(1., std::min(width - 38 * s, height - 78 * s));
    result.dial = {(width - diameter) / 2, 34 * s, diameter, diameter};
    result.time = {result.dial.x + 5 * s, result.dial.y + diameter * .30, diameter - 10 * s, 38 * s};
    result.caption = {result.dial.x + 10 * s, result.time.y + 37 * s, diameter - 20 * s, 18 * s};
    const double groupWidth = 124 * s;
    result.start = {(width - groupWidth) / 2, height - 38 * s, 88 * s, 28 * s};
    result.reset = {result.start.x + 96 * s, result.start.y, 28 * s, 28 * s};
    return result;
}

struct ModernTimer::Impl {
    std::unique_ptr<cybercanvas::Path> progress;
    std::tuple<double, double, double, double> key{};

    void prepare(cdsdk::Canvas& canvas, Rect dial, double fraction) {
        const auto next = std::tuple{dial.x, dial.y, dial.width, fraction};
        if (progress && next == key) {
            return;
        }
        key = next;
        progress.reset();
        if (fraction <= 0) {
            return;
        }
        progress = std::make_unique<cybercanvas::Path>(canvas.factory.Get());
        progress->moveTo(dialPoint(dial, 120), false);
        const double sweep = 300 * fraction;
        progress->arcTo(dialPoint(dial, 120 + sweep), {dial.width / 2, dial.height / 2}, 0,
                        cybercanvas::ArcSweep::Clockwise,
                        sweep > 180 ? cybercanvas::ArcSize::Large : cybercanvas::ArcSize::Small);
        progress->finish();
    }
};

ModernTimer::ModernTimer() : impl_(std::make_unique<Impl>()) {}

ModernTimer::~ModernTimer() = default;

void ModernTimer::paint(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                        const cdsdk::Settings& settings, const Data& data, double width, double height) {
    const auto appearance = cdsdk::widgetAppearance(settings);
    const auto layout = modernTimerLayout(width, height);
    const double s = layout.scale;
    const bool english = settings.at("language").text == "en";
    const bool dark = brightness(appearance.surface) < 140;
    const auto onAccent = brightness(appearance.accent) > 150 ? 0x202226FFu : 0xFFFFFFFFu;
    const auto base = cdsdk::mixColor(appearance.surface, appearance.gradientEnd, appearance.gradient ? .5 : 0);
    const auto track = cdsdk::mixColor(base, appearance.secondary, dark ? .40 : .18);
    const auto tint = cdsdk::mixColor(base, appearance.foreground, dark ? .17 : .06);
    cdsdk::widgetBackground(canvas, appearance, {0, 0, width, height});
    const auto outline = cdsdk::mixColor(base, appearance.foreground, dark ? .12 : .09);
    if (appearance.background) {
        canvas.strokeBox({.4, .4, width - .8, height - .8}, appearance.radius, outline, {.width = .65});
    }
    controls.icons.paint(canvas, layout.titleIcon, "timer", appearance.foreground);
    const std::wstring title = data.resting                              ? (english ? L"Break" : L"休息")
                               : settings.at("mode").text == "countdown" ? (english ? L"Countdown" : L"倒计时")
                                                                         : (english ? L"Focus" : L"专注");
    text(canvas, fonts, title, 12 * s, layout.title, appearance.foreground, false, true);
    const auto& dial = layout.dial;
    canvas.oval(dial.x + dial.width / 2, dial.y + dial.height / 2, dial.width / 2, dial.height / 2, track, 2.5 * s);
    const double total = double(settings.at(data.resting ? "break_minutes" : "focus_minutes").integer * 60);
    const double fraction = std::clamp(double(data.remaining) / std::max(1., total), 0., 1.);
    impl_->prepare(canvas, dial, fraction);
    if (impl_->progress) {
        canvas.stroke(*impl_->progress, appearance.accent, {.width = 2.5 * s, .cap = cybercanvas::LineCap::Round});
    }
    for (int tick = 0; tick < 7; ++tick) {
        const double angle = 135 + tick * 45;
        const auto start = dialPoint(dial, angle, 6 * s), end = dialPoint(dial, angle, 10 * s);
        canvas.line(start.x, start.y, end.x, end.y, appearance.secondary, 1 * s);
    }
    const auto remaining = std::max<int64_t>(0, data.remaining);
    const auto value = (remaining / 60 < 10 ? L"0" : L"") + std::to_wstring(remaining / 60) + L":" +
                       (remaining % 60 < 10 ? L"0" : L"") + std::to_wstring(remaining % 60);
    auto font = cdsdk::textStyle(fonts, 32 * s);
    font.weight = cybercanvas::FontWeight::SemiBold;
    font.tabularFigures = true;
    static const std::array<std::wstring, 1> references{L"88:88"};
    const auto number = canvas.fitTextInk(value, font, layout.time, references);
    canvas.ink(appearance.foreground);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(number.origin.x), float(number.origin.y)), number.layout.Get(),
                                  canvas.brush.Get());
    text(canvas, fonts, data.finished ? (english ? L"Completed" : L"已完成") : (english ? L"Time left" : L"剩余时间"),
         10 * s, layout.caption, appearance.secondary);
    auto theme = dark ? cybercanvas::WidgetTheme::dark() : cybercanvas::WidgetTheme::light();
    theme.surface = 0;
    theme.foreground = appearance.foreground;
    theme.accent = appearance.accent;
    theme.onAccent = onAccent;
    theme.radius = 14 * s;
    cybercanvas::Button start(1, layout.start, {}, cybercanvas::ButtonStyle::Filled);
    start.background(canvas, theme, controls.visual(1));
    const auto buttonTitle = data.running ? (english ? L"Pause" : L"暂停") : (english ? L"Start" : L"开始");
    controls.icons.paint(canvas, {layout.start.x + 14 * s, layout.start.y + 6 * s, 16 * s, 16 * s},
                         data.running ? "pause" : "play", onAccent);
    text(canvas, fonts, buttonTitle, 12 * s,
         {layout.start.x + 35 * s, layout.start.y, layout.start.width - 43 * s, layout.start.height}, onAccent, true,
         true);
    theme.surface = tint;
    cybercanvas::IconButton reset(2, layout.reset, "rotate-ccw", {}, cybercanvas::ButtonStyle::Filled);
    theme.accent = tint;
    theme.onAccent = appearance.foreground;
    reset.round = true;
    reset.iconSize = 16 * s;
    reset.draw(canvas, theme, controls.icons.painter(), controls.visual(2));
}

}  // namespace productivity
