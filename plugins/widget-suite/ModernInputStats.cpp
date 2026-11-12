#include "plugins/widget-suite/ModernInputStats.h"

#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/PluginApi.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace widgetplugin {
namespace {
using cybercanvas::Rect;

std::wstring countText(uint64_t value) {
    auto text = std::to_wstring(value);
    for (int index = int(text.size()) - 3; index > 0; index -= 3) {
        text.insert(size_t(index), 1, L',');
    }
    return text;
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& text, Rect bounds, double size,
           uint32_t color, bool bold = false) {
    auto value = cdsdk::label(
        fonts, text, size,
        D2D1::RectF(float(bounds.x), float(bounds.y), float(bounds.x + bounds.width), float(bounds.y + bounds.height)),
        color, false, true);
    value.font.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    value.font.tabularFigures = true;
    value.minimumSize = std::min(size, 8.);
    value.draw(canvas);
}
}  // namespace

InputStatsLayout arrangeInputStats(double width, double height) {
    InputStatsLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 100 || height < 32) {
        return result;
    }
    result.bounds = {0, 0, width, height};
    const double unit = std::min(width / 308., height / 88.);
    result.unit = unit;
    const double pad = 12 * unit, gap = 24 * unit, columnWidth = (width - 2 * pad - gap) / 2;
    const double top = (height - 88 * unit) / 2;
    result.divider = {width / 2 - .35 * unit, top + 12 * unit, .7 * unit, 64 * unit};
    for (size_t index = 0; index < result.columns.size(); ++index) {
        const double left = pad + index * (columnWidth + gap);
        result.columns[index] = {{left, top + 8 * unit, 20 * unit, 20 * unit},
                                 {left + 26 * unit, top + 10 * unit, columnWidth - 60 * unit, 16 * unit},
                                 {left + columnWidth - 30 * unit, top + 11 * unit, 30 * unit, 14 * unit},
                                 {left, top + 30 * unit, columnWidth, 34 * unit},
                                 {left, top + 66 * unit, columnWidth, 15 * unit}};
    }
    return result;
}

void drawInputStats(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
                    const cdsdk::WidgetAppearance& appearance, const cdsdk::Settings& settings,
                    const CdInputStats& stats, const InputStatsLayout& layout) {
    if (layout.bounds.width <= 0 || layout.bounds.height <= 0) {
        return;
    }
    const bool english = settings.at("language").text == "en";
    const bool active = stats.status & CD_INPUT_STATS_ACTIVE;
    const bool totals = settings.at("show_total").integer != 0;
    const double unit = layout.unit;
    const auto line = cdsdk::mixColor(appearance.surface, appearance.foreground, .10);
    cdsdk::widgetBackground(canvas, appearance, layout.bounds);
    canvas.box(layout.divider.x, layout.divider.y, layout.divider.width, layout.divider.height, .35 * unit, line);
    const uint64_t today[]{stats.keyboard_today, stats.mouse_today}, total[]{stats.keyboard_total, stats.mouse_total};
    for (size_t index = 0; index < layout.columns.size(); ++index) {
        const auto& column = layout.columns[index];
        const auto accent = uint32_t(settings.at(index ? "mouse_color" : "keyboard_color").integer);
        const auto soft = cdsdk::mixColor(appearance.surface, accent, .12);
        const auto numberInk = cdsdk::mixColor(appearance.foreground, accent, .28);
        canvas.box(column.icon.x, column.icon.y, column.icon.width, column.icon.height, 5 * unit, soft);
        controls.icons.paint(canvas, {column.icon.x + 3 * unit, column.icon.y + 3 * unit, 14 * unit, 14 * unit},
                             index ? "mouse" : "keyboard", accent);
        label(canvas, fonts, index ? (english ? L"Mouse" : L"鼠标") : (english ? L"Keyboard" : L"键盘"), column.title,
              11.5 * unit, appearance.foreground, true);
        label(canvas, fonts, english ? L"TODAY" : L"今日", column.today, 9 * unit, appearance.secondary);
        auto number = column.count;
        if (!totals && active) {
            number.height += 7 * unit;
        }
        label(canvas, fonts, active ? countText(today[index]) : L"—", number, (totals ? 30 : 34) * unit, numberInk,
              true);
        if (totals || !active) {
            auto caption = active ? (english ? L"Total  " : L"累计  ") + countText(total[index])
                                  : std::wstring(english ? L"Not recording" : L"统计未运行");
            if (stats.status & CD_INPUT_STATS_STORAGE_ERROR) {
                caption += english ? L" · Unsaved" : L" · 未保存";
            }
            label(canvas, fonts, caption, column.total, 11 * unit, appearance.secondary);
        }
    }
}
}  // namespace widgetplugin
