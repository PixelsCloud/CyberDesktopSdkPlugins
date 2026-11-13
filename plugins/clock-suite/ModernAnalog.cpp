#include "plugins/clock-suite/ModernAnalog.h"

#include <CyberCanvas/DesktopWidgets.h>
#include <CyberCanvas/Path.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Language.h>
#include <sdk/Typography.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <tuple>

#include "plugins/clock-suite/Clock.h"

namespace clockplugin {
namespace {
using CanvasRect = cybercanvas::Rect;

std::wstring two(int value) {
    return value < 10 ? L"0" + std::to_wstring(value) : std::to_wstring(value);
}

std::wstring weekday(Time time, bool english) {
    constexpr const wchar_t* zh[]{L"星期日", L"星期一", L"星期二", L"星期三", L"星期四", L"星期五", L"星期六"};
    constexpr const wchar_t* en[]{L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"};
    return cdsdk::displayText(english ? en[std::clamp(time.weekday, 0, 6)] : zh[std::clamp(time.weekday, 0, 6)]);
}

std::wstring date(Time time, const Options& options, bool compact) {
    const bool shortDate =
        options.dateFormat == "short" || (compact && options.language == "en" && options.dateFormat == "auto");
    if (shortDate) {
        return two(time.month) + L"/" + two(time.day);
    }
    if (options.language == "en") {
        return std::to_wstring(time.year) + L"-" + two(time.month) + L"-" + two(time.day);
    }
    return ((!compact || options.dateFormat == "long") ? std::to_wstring(time.year) + L"年" : L"") +
           std::to_wstring(time.month) + L"月" + std::to_wstring(time.day) + L"日";
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, double size,
           CanvasRect bounds, uint32_t color, bool centered = true, bool emphasized = false) {
    auto style = cdsdk::textStyle(fonts, size, centered);
    if (emphasized) {
        style.weight = cybercanvas::FontWeight::Medium;
    }
    cybercanvas::Label item{bounds, cdsdk::displayText(value), style, color};
    item.fit = true;
    item.minimumSize = std::min(8., size);
    item.draw(canvas);
}

cybercanvas::Point point(CanvasRect dial, double angle, double radius) {
    return {dial.x + dial.width / 2 + std::sin(angle) * radius, dial.y + dial.height / 2 - std::cos(angle) * radius};
}
}  // namespace

ModernAnalogLayout modernAnalogLayout(Spec spec, const Options& options, double width, double height) {
    ModernAnalogLayout g;
    const bool wide = spec.columns == 4, tall = spec.rows == 2;
    const double rw = wide ? 308 : 148, rh = tall ? 188 : 88;
    const double s = std::clamp(std::min(width / rw, height / rh) * options.sizePercent / 100., .25, 2.);
    const double x = (width - rw * s) / 2, y = (height - rh * s) / 2;
    const auto rect = [&](double rx, double ry, double w, double h) {
        return CanvasRect{x + rx * s, y + ry * s, w * s, h * s};
    };
    g.scale = s;
    if (wide) {
        g.dial = rect(15, 14, 60, 60);
        g.separator = x + 92 * s;
        g.time = rect(111, options.date ? 13 : 22, options.weekday ? 115 : 181, 44);
        if (options.date) {
            g.date = rect(112, 57, 180, 22);
        }
        if (options.weekday) {
            g.weekday = rect(238, 19, 54, 21);
        }
    } else if (!tall) {
        g.dial = rect(9, 15, 58, 58);
        const double total = 28 + (options.date ? 26 : 0) + (options.weekday ? 23 : 0);
        double top = (88 - total) / 2;
        g.time = rect(77, top, 62, 28);
        if (options.date && options.weekday) {
            g.time.y += 5 * s;
        }
        top += 36;
        if (options.date) {
            g.date = rect(78, top, 60, 18);
            top += 23;
        }
        if (options.weekday) {
            g.weekday = rect(78, top, 60, 15);
        }
    } else {
        g.dial = rect(31, 18, 86, 86);
        const double total = 31 + (options.date ? 24 : 0) + (options.weekday ? 20 : 0);
        double top = 112 + (73 - total) / 2;
        g.time = rect(12, top, 124, 31);
        top += 35;
        if (options.date) {
            g.date = rect(12, top, 124, 20);
            top += 20;
        }
        if (options.weekday) {
            g.weekday = rect(12, top, 124, 19);
        }
    }
    return g;
}

struct ModernAnalog::Impl {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round;
    std::unique_ptr<cybercanvas::Path> hours, minutes;
    std::tuple<double, double, double, bool> key{};
    std::array<CanvasRect, 4> labels{};

    void prepare(cdsdk::Canvas& canvas, CanvasRect dial, bool compactDial) {
        const auto next = std::tuple{dial.x, dial.y, dial.width, compactDial};
        if (hours && factory == canvas.factory && key == next) {
            return;
        }
        if (factory != canvas.factory) {
            factory = canvas.factory;
            round.Reset();
            const auto style = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                           D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
            cdsdk::require(factory->CreateStrokeStyle(style, nullptr, 0, round.GetAddressOf()));
        }
        key = next;
        hours = std::make_unique<cybercanvas::Path>(factory.Get());
        minutes.reset();
        if (!compactDial) {
            minutes = std::make_unique<cybercanvas::Path>(factory.Get());
        }
        const double r = dial.width / 2, s = r / (compactDial ? 29 : 43);
        for (int tick = 0; tick < 60; ++tick) {
            const bool hour = tick % 5 == 0;
            if (!hour && compactDial) {
                continue;
            }
            auto& path = hour ? *hours : *minutes;
            path.moveTo(point(dial, tick * std::numbers::pi / 30, r - (hour ? 4.8 : 3.2) * s), false)
                .lineTo(point(dial, tick * std::numbers::pi / 30, r - 1.8 * s));
        }
        hours->finish();
        if (minutes) {
            minutes->finish();
        }
        const double font = (compactDial ? 8 : 9) * s;
        for (size_t index = 0; index < labels.size(); ++index) {
            const auto p = point(dial, index * std::numbers::pi / 2, r - 11 * s);
            labels[index] = {p.x - 9 * s, p.y - font, 18 * s, 2 * font};
        }
    }
};

ModernAnalog::ModernAnalog() : impl_(std::make_unique<Impl>()) {}

ModernAnalog::~ModernAnalog() = default;

void ModernAnalog::paint(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, Spec spec, const Options& options,
                         Time time, double width, double height) {
    const auto& appearance = options.appearance;
    const auto g = modernAnalogLayout(spec, options, width, height);
    const double s = g.scale;
    const bool tall = spec.rows == 2, wide = spec.columns == 4;
    const auto base = cdsdk::mixColor(appearance.surface, appearance.gradientEnd, appearance.gradient ? .5 : 0);
    const bool dark = (.2126 * (base >> 24) + .7152 * ((base >> 16) & 255) + .0722 * ((base >> 8) & 255)) < 140;
    const auto edge = cdsdk::mixColor(base, appearance.foreground, dark ? .16 : .12);
    const double faceMix = tall ? (dark ? .045 : .035) : (dark ? .075 : .06);
    const auto face = cdsdk::mixColor(base, dark ? appearance.foreground : appearance.accent, faceMix);
    const auto dialEdge = tall ? edge : cdsdk::mixColor(base, appearance.foreground, dark ? .34 : .28);
    const auto tick =
        tall ? cdsdk::mixColor(face, appearance.secondary, .72) : cdsdk::mixColor(face, appearance.foreground, .68);
    const auto numerals = tall ? appearance.secondary : cdsdk::mixColor(face, appearance.foreground, .84);
    const auto tint = cdsdk::mixColor(base, appearance.accent, dark ? .22 : .12);
    cdsdk::widgetBackground(canvas, appearance, {0, 0, width, height});
    if (appearance.background) {
        canvas.strokeBox({.4, .4, width - .8, height - .8}, appearance.radius, edge, {.width = .65});
    }
    const auto& d = g.dial;
    const double r = d.width / 2;
    canvas.oval(d.x + r, d.y + r, r, r, face);
    canvas.oval(d.x + r, d.y + r, r, r, dialEdge, (tall ? .65 : .9) * s);
    impl_->prepare(canvas, d, !tall);
    canvas.stroke(*impl_->hours, tick, {.width = (tall ? .9 : 1.15) * s, .cap = cybercanvas::LineCap::Round});
    if (impl_->minutes) {
        canvas.stroke(*impl_->minutes, cdsdk::mixColor(face, tick, .55), {.width = .4 * s});
    }
    constexpr const wchar_t* digits[]{L"12", L"3", L"6", L"9"};
    for (size_t index = 0; index < impl_->labels.size(); ++index) {
        label(canvas, fonts, digits[index], (tall ? 9 : 8) * s, impl_->labels[index], numerals, true, !tall);
    }
    const double seconds = time.second + (options.seconds && options.smooth ? time.millisecond / 1000. : 0);
    const double minute = time.minute + seconds / 60., hour = time.hour % 12 + minute / 60.;
    const auto hand = [&](double angle, double length, double thickness, uint32_t color, double tail) {
        const auto start = point(d, angle, -tail), end = point(d, angle, length);
        canvas.ink(color);
        canvas.target->DrawLine(D2D1::Point2F(float(start.x), float(start.y)),
                                D2D1::Point2F(float(end.x), float(end.y)), canvas.brush.Get(), float(thickness),
                                impl_->round.Get());
    };
    hand(hour * std::numbers::pi / 6, r * .46, (tall ? 2.3 : 1.8) * s, appearance.foreground, 1.2 * s);
    hand(minute * std::numbers::pi / 30, r * .70, (tall ? 1.5 : 1.2) * s, appearance.foreground, 1.7 * s);
    if (options.seconds) {
        hand(seconds * std::numbers::pi / 30, r * .82, .65 * s, appearance.accent, r * .14);
    }
    canvas.oval(d.x + r, d.y + r, 1.8 * s, 1.8 * s, appearance.foreground);
    canvas.oval(d.x + r, d.y + r, .8 * s, .8 * s, appearance.accent);
    const int hourValue = options.twelveHour ? (time.hour % 12 ? time.hour % 12 : 12) : time.hour;
    const auto value = two(hourValue) + L":" + two(time.minute);
    auto font = cdsdk::textStyle(fonts, (wide ? 38 : tall ? 28 : 22) * s, tall);
    font.weight = cybercanvas::FontWeight::SemiBold;
    font.tabularFigures = true;
    static const std::array<std::wstring, 1> samples{L"88:88"};
    const auto number = canvas.fitTextInk(value, font, g.time, samples);
    canvas.ink(appearance.foreground);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(number.origin.x), float(number.origin.y)), number.layout.Get(),
                                  canvas.brush.Get());
    if (wide) {
        canvas.line(g.separator, d.y + 2 * s, g.separator, d.y + d.height - 2 * s, edge, .8);
    }
    if (options.date) {
        label(canvas, fonts, date(time, options, !wide && !tall), (wide ? 13 : 11) * s, g.date, appearance.secondary,
              tall);
    }
    if (options.weekday) {
        if (wide) {
            canvas.box(g.weekday.x, g.weekday.y, g.weekday.width, g.weekday.height, g.weekday.height / 2, tint);
        }
        label(canvas, fonts, weekday(time, options.language == "en"), 10 * s, g.weekday, appearance.accent,
              wide || tall);
    }
}
}  // namespace clockplugin
