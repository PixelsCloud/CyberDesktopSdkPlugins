#include "plugins/productivity-suite/ModernDisk.h"

#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Language.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "plugins/productivity-suite/CapacityText.h"
#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
namespace {
using cybercanvas::Rect;

void box(cdsdk::Canvas& canvas, Rect r, double radius, uint32_t color) {
    canvas.box(r.x, r.y, r.width, r.height, radius, color);
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, Rect r, double size,
           uint32_t color, bool center = false, bool bold = false, bool right = false) {
    auto text = cdsdk::label(fonts, cdsdk::displayText(value), size,
                             D2D1::RectF(float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height)), color,
                             center, true);
    text.minimumSize = std::min(7., size);
    text.font.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    text.font.tabularFigures = true;
    if (right) {
        text.font.align = cybercanvas::TextAlign::End;
    }
    text.draw(canvas);
}

void reading(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value,
             const std::wstring& suffix, Rect area, double size, double suffixSize, double gap, uint32_t color) {
    auto font = cdsdk::textStyle(fonts, size, false);
    font.weight = cybercanvas::FontWeight::Medium;
    font.tabularFigures = true;
    auto unitFont = cdsdk::textStyle(fonts, suffixSize, false);
    const auto unit = canvas.measureTextInk(suffix, unitFont);
    auto number =
        canvas.fitTextInk(value, font, {area.x, area.y, std::max(1., area.width - unit.width - gap), area.height});
    const double shift = area.x - number.bounds.x;
    number.origin.x += shift;
    number.bounds.x += shift;
    canvas.ink(color);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(number.origin.x), float(number.origin.y)), number.layout.Get(),
                                  canvas.brush.Get());
    if (!suffix.empty()) {
        const auto layout = canvas.nativeTextLayout(suffix, unitFont, {1000, 1000});
        canvas.target->DrawTextLayout(
            D2D1::Point2F(float(number.bounds.x + number.bounds.width + gap - unit.x),
                          float(number.bounds.y + number.bounds.height - unit.height - unit.y)),
            layout.Get(), canvas.brush.Get());
    }
}

bool dark(uint32_t color) {
    return .2126 * (color >> 24) + .7152 * ((color >> 16) & 255) + .0722 * ((color >> 8) & 255) < 140;
}
}  // namespace

DiskReading diskReading(const Data& data) {
    if (!data.valid || data.total == 0 || data.free > data.total) {
        return {};
    }
    const double fraction = double(data.total - data.free) / double(data.total);
    return {fraction, true, fraction >= .90};
}

ModernDiskLayout modernDiskLayout(bool large, double width, double height) {
    ModernDiskLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 40 || height < 40) {
        return result;
    }
    const double s = std::min(width / 148, height / (large ? 188 : 88)), pad = (large ? 12 : 10) * s;
    result.bounds = {0, 0, width, height};
    result.scale = s;
    result.large = large;
    if (!large) {
        result.icon = {pad, pad + .5 * s, 15 * s, 15 * s};
        result.drive = {pad + 20 * s, pad, width - 2 * pad - 70 * s, 16 * s};
        result.status = {width - pad - 48 * s, pad, 48 * s, 16 * s};
        result.usage = {pad, pad + 21 * s, width - 2 * pad - 58 * s, 31 * s};
        result.freeLabel = {width - pad - 55 * s, pad + 22 * s, 55 * s, 11 * s};
        result.freeValue = {result.freeLabel.x, pad + 34 * s, 55 * s, 15 * s};
        result.track = {pad, height - pad - 8 * s, width - 2 * pad, 4 * s};
    } else {
        result.icon = {pad, pad, 27 * s, 27 * s};
        result.drive = {pad + 34 * s, pad, width - 2 * pad - 34 * s, 16 * s};
        result.total = {result.drive.x, pad + 17 * s, result.drive.width, 13 * s};
        result.usedLabel = {pad, pad + 40 * s, width - 2 * pad, 13 * s};
        result.freePanel = {pad, height - pad - 42 * s, width - 2 * pad, 42 * s};
        result.track = {pad, result.freePanel.y - 15 * s, width - 2 * pad, 5 * s};
        result.usage = {pad, pad + 55 * s, width - 2 * pad, result.track.y - 10 * s - (pad + 55 * s)};
        result.freeLabel = {pad + 8 * s, result.freePanel.y + 5 * s, result.freePanel.width - 16 * s, 12 * s};
        result.freeValue = {pad + 8 * s, result.freePanel.y + 20 * s, result.freePanel.width - 61 * s, 16 * s};
        result.statusIcon = {width - pad - 20 * s, result.freePanel.y + 8 * s, 12 * s, 12 * s};
        result.status = {width - pad - 48 * s, result.freePanel.y + 25 * s, 40 * s, 11 * s};
    }
    return result;
}

void paintModernDisk(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                     const cdsdk::Settings& settings, const Data& data, const ModernDiskLayout& layout) {
    if (layout.bounds.width <= 0 || layout.bounds.height <= 0) {
        return;
    }
    const auto style = cdsdk::widgetAppearance(settings);
    const auto usage = diskReading(data);
    const double s = layout.scale;
    const bool english = settings.at("language").text == "en", isDark = dark(style.surface);
    CdSettingValue warning{};
    const uint32_t warningColor =
        settings.get("warning_color", &warning, sizeof(warning)) == CD_OK ? uint32_t(warning.integer) : 0xB18643FF;
    const uint32_t tone = !usage.valid ? style.secondary
                          : usage.warning
                              ? (isDark ? cdsdk::mixColor(warningColor, style.foreground, .25) : warningColor)
                              : style.accent;
    const uint32_t soft = cdsdk::mixColor(style.surface, tone, isDark ? .12 : .09);
    cdsdk::widgetBackground(canvas, style, layout.bounds);
    if (layout.large) {
        box(canvas, layout.icon, 8 * s, cdsdk::mixColor(style.surface, style.accent, isDark ? .18 : .10));
    }
    const auto icon = layout.icon;
    const double inset = layout.large ? 5 * s : 0;
    controls.icons.paint(canvas, {icon.x + inset, icon.y + inset, icon.width - 2 * inset, icon.height - 2 * inset},
                         "hard-drive", style.accent);
    label(canvas, fonts, wide(settings.at("drive").text), layout.drive, (layout.large ? 13 : 12) * s, style.secondary,
          false, true);
    const auto status =
        !usage.valid ? (data.loading ? (english ? L"Loading" : L"读取中") : (english ? L"Unavailable" : L"不可用"))
        : usage.warning ? (english ? L"Low space" : L"空间紧张")
                        : (english ? L"Healthy" : L"空间充足");
    if (layout.large) {
        label(canvas, fonts, (english ? L"Total " : L"总计 ") + (usage.valid ? capacityText(data.total) : L"—"),
              layout.total, 9.5 * s, style.secondary);
        label(canvas, fonts, english ? L"Used" : L"已使用", layout.usedLabel, 10 * s, style.secondary);
        box(canvas, layout.freePanel, 8 * s, soft);
        controls.icons.paint(canvas, layout.statusIcon,
                             usage.warning ? "triangle-alert"
                             : usage.valid ? "circle-check"
                                           : "circle-alert",
                             tone);
    } else {
        box(canvas, layout.status, 4 * s, soft);
    }
    label(canvas, fonts, status, layout.status, 9 * s, tone, true);
    reading(canvas, fonts, usage.valid ? std::to_wstring(std::lround(usage.fraction * 100)) : L"—",
            usage.valid ? L"%" : L"", layout.usage, (layout.large ? 41 : 29) * s, (layout.large ? 16 : 12) * s, 2 * s,
            style.foreground);
    label(canvas, fonts, layout.large ? (english ? L"Free space" : L"可用空间") : (english ? L"Free" : L"可用"),
          layout.freeLabel, 9 * s, style.secondary, false, false, !layout.large);
    const auto free = usage.valid ? capacityText(data.free) : L"—";
    if (layout.large) {
        const auto split = free.find_last_of(L' ');
        reading(canvas, fonts, split == std::wstring::npos ? free : free.substr(0, split),
                split == std::wstring::npos ? L"" : free.substr(split + 1), layout.freeValue, 16 * s, 9.5 * s, 3 * s,
                style.foreground);
    } else {
        label(canvas, fonts, free, layout.freeValue, 10.5 * s, style.foreground, false, true, true);
    }
    const auto bar = layout.track;
    box(canvas, bar, bar.height / 2, style.track);
    if (usage.valid && usage.fraction > 0) {
        box(canvas, {bar.x, bar.y, bar.width * usage.fraction, bar.height}, bar.height / 2, tone);
    }
}
}  // namespace productivity
