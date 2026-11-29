#include "plugins/clock-suite/LcdClock.h"

#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Icons.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "plugins/clock-suite/Clock.h"

namespace clockplugin {
using Microsoft::WRL::ComPtr;

namespace {
constexpr std::array<unsigned, 10> kSegmentMasks{0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};

uint32_t rgba(CdColor c) {
    return (uint32_t(c.r) << 24) | (uint32_t(c.g) << 16) | (uint32_t(c.b) << 8) | c.a;
}

D2D1_COLOR_F nativeColor(CdColor color, double opacity = 1) {
    return D2D1::ColorF(color.r / 255.f, color.g / 255.f, color.b / 255.f, float(color.a / 255. * opacity));
}

Rect clockRect(cybercanvas::Rect area) {
    return {area.x, area.y, area.width, area.height};
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, std::wstring_view value, cybercanvas::Rect area,
           double size, uint32_t color, bool center = true, bool bold = false) {
    if (value.empty() || area.width <= 0 || area.height <= 0) {
        return;
    }
    auto item =
        cdsdk::label(fonts, std::wstring(value), size,
                     D2D1::RectF(float(area.x), float(area.y), float(area.x + area.width), float(area.y + area.height)),
                     color, center, true);
    item.minimumSize = std::min(6., size);
    item.font.weight = bold ? cybercanvas::FontWeight::Medium : cybercanvas::FontWeight::Normal;
    item.font.tabularFigures = true;
    item.draw(canvas);
}

std::wstring two(int value) {
    return std::wstring(value < 10 ? L"0" : L"") + std::to_wstring(value);
}
}  // namespace

LcdClockLayout arrangeLcdClock(Spec spec, const Options& options, double width, double height) {
    LcdClockLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 32 || height < 24) {
        return result;
    }
    result.wide = spec.columns == 4;
    result.unit = std::min(width / (result.wide ? 308 : 148), height / 88);
    const double u = result.unit, pad = (result.wide ? 10 : 8) * u;
    const double innerHeight = height - 2 * pad;
    const bool metadata = options.date || options.weekday;
    if (result.wide) {
        const double left = metadata ? 44 * u : 0, right = options.seconds ? 44 * u : 0;
        const double leftGap = left ? 10 * u : 0, rightGap = right ? 10 * u : 0;
        result.time = {pad + left + leftGap, pad, width - 2 * pad - left - right - leftGap - rightGap, innerHeight};
        const double y = pad + (innerHeight - 68 * u) / 2;
        if (options.date) {
            result.month = {pad, y, left, 14 * u};
            result.day = {pad, y + 14 * u, left, 36 * u};
        }
        if (options.weekday) {
            result.weekday = {pad, options.date ? y + 53 * u : height / 2 - 12 * u, left,
                              options.date ? 15 * u : 24 * u};
        }
        if (left) {
            result.leftDivider = pad + left + leftGap / 2;
        }
        if (right) {
            const double x = width - pad - right;
            result.secondLabel = {x, y, right, 13 * u};
            result.second = {x, y + 17 * u, right, 35 * u};
            result.format = {x, y + 55 * u, right, 13 * u};
            result.rightDivider = x - rightGap / 2;
        }
    } else {
        result.footer = metadata || options.seconds || options.twelveHour;
        const double footerHeight = result.footer ? 18 * u : 0, gap = result.footer ? 4 * u : 0;
        result.time = {pad, pad, width - 2 * pad, innerHeight - footerHeight - gap};
        const double y = height - pad - footerHeight, right = options.seconds ? 24 * u : 0;
        if (options.date) {
            result.calendarIcon = {pad, y + 3 * u, 12 * u, 12 * u};
        }
        const double x = options.date ? pad + 16 * u : pad;
        result.caption = {x, y, width - pad - x - right - (right ? 6 * u : 0), footerHeight};
        if (options.seconds) {
            result.second = {width - pad - right + 2 * u, y + 2 * u, right - 4 * u, footerHeight - 4 * u};
        }
    }
    return result;
}

struct LcdClock::Impl {
    std::array<ComPtr<ID2D1PathGeometry>, 7> segments;
    std::array<float, kSegmentMasks.size()> leadingEdges{};
    ComPtr<ID2D1Factory> segmentFactory;
    cdsdk::Icons icons;

    void led(cdsdk::Canvas& canvas, Rect r, CdColor color, const Options& options, double radius) {
        const double glow = std::clamp(options.glowPercent / 100., 0., 1.);
        for (int layer = 6; layer >= 1 && glow > 0; --layer) {
            const double spread = layer * std::min(1., std::min(r.width, r.height) * .16) * glow;
            auto halo = options.accent;
            halo.a = uint8_t(255 * glow * .045 * (7 - layer));
            canvas.box(r.x - spread, r.y - spread, r.width + 2 * spread, r.height + 2 * spread, radius + spread,
                       rgba(halo));
        }
        canvas.box(r.x, r.y, r.width, r.height, radius, rgba(color));
    }

    void segmentShapes(cdsdk::Canvas& canvas) {
        const auto& factory = canvas.factory;
        if (segmentFactory != factory) {
            for (auto& segment : segments) {
                segment.Reset();
            }
            segmentFactory = factory;
        }
        if (segments[0]) {
            return;
        }
        const std::array<std::array<D2D1_POINT_2F, 6>, 7> points{
            {{{{.14f, .07f}, {.24f, 0}, {.77f, 0}, {.87f, .07f}, {.75f, .16f}, {.25f, .16f}}},
             {{{.88f, .10f}, {.96f, .18f}, {.94f, .86f}, {.86f, .96f}, {.78f, .85f}, {.80f, .22f}}},
             {{{.86f, 1.04f}, {.94f, 1.13f}, {.92f, 1.83f}, {.82f, 1.91f}, {.75f, 1.80f}, {.77f, 1.16f}}},
             {{{.12f, 1.94f}, {.22f, 1.85f}, {.74f, 1.85f}, {.84f, 1.94f}, {.73f, 2}, {.23f, 2}}},
             {{{.03f, 1.12f}, {.12f, 1.04f}, {.20f, 1.15f}, {.18f, 1.80f}, {.10f, 1.91f}, {.02f, 1.83f}}},
             {{{.05f, .18f}, {.15f, .10f}, {.22f, .22f}, {.20f, .85f}, {.12f, .96f}, {.04f, .86f}}},
             {{{.13f, 1}, {.24f, .92f}, {.74f, .92f}, {.85f, 1}, {.74f, 1.08f}, {.24f, 1.08f}}}}};
        leadingEdges.fill(1);
        for (size_t i = 0; i < segments.size(); ++i) {
            auto path = canvas.path();
            path.moveTo({points[i][0].x, points[i][0].y});
            float left = points[i][0].x;
            for (size_t vertex = 1; vertex < points[i].size(); ++vertex) {
                path.lineTo({points[i][vertex].x, points[i][vertex].y});
                left = std::min(left, points[i][vertex].x);
            }
            for (size_t digit = 0; digit < kSegmentMasks.size(); ++digit) {
                if (kSegmentMasks[digit] & (1u << i)) {
                    leadingEdges[digit] = std::min(leadingEdges[digit], left);
                }
            }
            path.close();
            segments[i] = path.geometry(factory.Get());
        }
    }

    void lcdDigit(cdsdk::Canvas& canvas, int digit, Rect r, const Options& options) {
        const auto& target = canvas.target;
        const auto& brush = canvas.brush;
        segmentShapes(canvas);
        D2D1_MATRIX_3X2_F previous;
        target->GetTransform(&previous);
        target->SetTransform(D2D1::Matrix3x2F::Scale(float(r.width), float(r.height / 2)) *
                             D2D1::Matrix3x2F::Translation(float(r.x), float(r.y)) * previous);
        const double glow = std::clamp(options.glowPercent / 100., 0., 1.);
        for (size_t i = 0; i < 7; ++i) {
            const bool lit = (kSegmentMasks[std::clamp(digit, 0, 9)] & (1u << i)) != 0;
            if (lit && glow > 0) {
                for (int layer = 5; layer >= 1; --layer) {
                    brush->SetColor(nativeColor(options.accent, glow * .05 * (6 - layer)));
                    target->DrawGeometry(segments[i].Get(), brush.Get(), float(layer * .028 * glow));
                }
            }
            brush->SetColor(nativeColor(options.primary, lit ? 1 : .055));
            target->FillGeometry(segments[i].Get(), brush.Get());
        }
        target->SetTransform(previous);
    }

    double lcdText(cdsdk::Canvas& canvas, std::wstring_view value, Rect box, const Options& options,
                   bool alignStart = false) {
        double units = 0;
        for (auto c : value) {
            units += c == L':' ? .35 : 1.14;
        }
        units -= .14;
        const double digitWidth =
                         std::min(box.width / std::max(1., units), box.height * .48) * options.sizePercent / 100.,
                     digitHeight = digitWidth * 2;
        double x = alignStart ? box.x : box.x + (box.width - units * digitWidth) * .5;
        if (alignStart && !value.empty() && value.front() >= L'0' && value.front() <= L'9') {
            segmentShapes(canvas);
            x -= leadingEdges[size_t(value.front() - L'0')] * digitWidth;
        }
        const double left = x + digitWidth * .02;
        const double y = box.y + (box.height - digitHeight) * .5;
        for (auto c : value) {
            if (c == L':') {
                const double side = std::max(1., digitWidth * .16);
                for (const double position : {.32, .68}) {
                    led(canvas, {x + digitWidth * .03, y + digitHeight * position - side * .5, side, side},
                        options.primary, options, side * .1);
                }
                x += digitWidth * .35;
            } else {
                lcdDigit(canvas, int(c - L'0'), {x, y, digitWidth, digitHeight}, options);
                x += digitWidth * 1.14;
            }
        }
        return left;
    }
};

LcdClock::LcdClock() : impl_(std::make_unique<Impl>()) {}

LcdClock::~LcdClock() = default;

void LcdClock::bind(const CdCreateContext& context) {
    impl_->icons.bind(context);
}

double LcdClock::text(cdsdk::Canvas& canvas, std::wstring_view value, Rect box, const Options& options,
                      bool alignStart) {
    return impl_->lcdText(canvas, value, box, options, alignStart);
}

void LcdClock::paint(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, Spec spec, const Options& options,
                     Time time, LcdClockText text, double width, double height) {
    auto layout = arrangeLcdClock(spec, options, width, height);
    const auto& style = options.appearance;
    const double u = layout.unit;
    cdsdk::widgetBackground(canvas, style, {0, 0, width, height});
    const double timeLeft = impl_->lcdText(canvas, text.time, clockRect(layout.time), options);
    if (!layout.wide) {
        const double inset = std::max(0., timeLeft - layout.time.x);
        layout.calendarIcon.x += inset;
        layout.caption.x += inset;
        layout.caption.width = std::max(0., layout.caption.width - inset);
    }
    const uint32_t line = cdsdk::mixColor(style.surface, style.foreground, .10);
    const uint32_t soft = cdsdk::mixColor(style.surface, style.accent, .09);
    if (layout.wide) {
        for (const auto x : {layout.leftDivider, layout.rightDivider}) {
            if (x > 0) {
                canvas.rectangle({x, height * .2, .65, height * .6}, line);
            }
        }
        if (options.date) {
            const auto month = options.dateFormat == "long" ? std::to_wstring(time.year) + L"/" + two(time.month)
                               : options.language == "en"   ? two(time.month) + L" /"
                                                            : std::to_wstring(time.month) + L"月";
            label(canvas, fonts, month, layout.month, 10 * u, style.secondary);
            label(canvas, fonts, two(time.day), layout.day, 28 * u, style.foreground, true, true);
        }
        if (options.weekday) {
            label(canvas, fonts, text.weekday, layout.weekday, (options.date ? 11 : 16) * u, style.secondary);
        }
        if (options.seconds) {
            label(canvas, fonts, options.language == "en" ? L"SEC" : L"秒", layout.secondLabel, 9 * u, style.secondary);
            auto seconds = options;
            seconds.primary = options.accent;
            impl_->lcdText(canvas, two(time.second), clockRect(layout.second), seconds);
            label(canvas, fonts, options.twelveHour ? time.hour < 12 ? L"AM" : L"PM" : L"24H", layout.format, 9 * u,
                  style.secondary);
        }
    } else if (layout.footer) {
        const double pad = 8 * u;
        canvas.rectangle({pad, layout.caption.y - 2 * u, width - 2 * pad, .5}, line);
        auto captionArea = layout.caption;
        if (options.date && !impl_->icons.paint(canvas, layout.calendarIcon, "calendar-days", style.secondary)) {
            captionArea.x -= 16 * u;
            captionArea.width += 16 * u;
        }
        std::wstring caption(text.caption);
        if (options.twelveHour) {
            caption += time.hour < 12 ? L" AM" : L" PM";
        }
        label(canvas, fonts, caption, captionArea, 10.5 * u, style.secondary, false);
        if (options.seconds) {
            const auto area = layout.second;
            canvas.box(area.x - 2 * u, area.y - 2 * u, area.width + 4 * u, area.height + 4 * u, 5 * u, soft);
            auto seconds = options;
            seconds.primary = options.accent;
            impl_->lcdText(canvas, two(time.second), clockRect(area), seconds);
        }
    }
}
}  // namespace clockplugin
