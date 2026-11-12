#include "plugins/widget-suite/ModernCalendar.h"

#include <CyberCanvas/DesktopWidgets.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {
namespace {
using cybercanvas::Rect;

D2D1_RECT_F native(Rect r) {
    return D2D1::RectF(float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height));
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, Rect bounds, double size,
           uint32_t color, bool centered = false, bool bold = false) {
    auto text = cdsdk::label(fonts, value, size, native(bounds), color, centered, true);
    text.font.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    text.font.tabularFigures = true;
    text.minimumSize = std::min(8., size);
    text.draw(canvas);
}

bool darkColor(uint32_t color) {
    return .2126 * (color >> 24) + .7152 * ((color >> 16) & 255) + .0722 * ((color >> 8) & 255) < 140;
}
}  // namespace

ModernCalendarLayout arrangeModernCalendar(double width, double height) {
    ModernCalendarLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 64 || height < 64) {
        return result;
    }
    result.bounds = {0, 0, width, height};
    result.unit = std::min(width / 308, height / 188);
    const double unit = result.unit, pad = 12 * unit, header = 26 * unit;
    const double top = pad + header + 10 * unit, contentHeight = height - pad - top;
    const double heroWidth = width * 78 / 308, right = pad + heroWidth + 12 * unit;
    result.icon = {pad, pad + .5 * unit, 25 * unit, 25 * unit};
    result.buttons = {Rect{width - pad - 51 * unit, pad, 24 * unit, header},
                      Rect{width - pad - 24 * unit, pad, 24 * unit, header}};
    result.heading = {result.icon.x + result.icon.width + 8 * unit, pad,
                      result.buttons[0].x - result.icon.x - result.icon.width - 14 * unit, header};
    const double heroTop = top + (contentHeight - 100 * unit) / 2;
    result.todayCaption = {pad, heroTop, heroWidth - 10 * unit, 18 * unit};
    result.todayNumber = {pad - 3 * unit, heroTop + 14 * unit, heroWidth - 5 * unit, 67 * unit};
    result.todayWeek = {pad, heroTop + 85 * unit, heroWidth - 10 * unit, 18 * unit};
    result.divider = {pad + heroWidth, top, .65, contentHeight};
    result.weekdays = {right, top, width - pad - right, 19 * unit};
    result.dates = {right, top + result.weekdays.height, result.weekdays.width, contentHeight - result.weekdays.height};
    result.dateSize = std::min(11 * width / 308, result.dates.height / 6 * .77);
    return result;
}

std::array<ModernCalendarCell, 42> modernCalendarCells(Date today, int offset, bool monday, bool adjacent) {
    const auto month = shiftMonth(today, offset);
    const int first = monthStart(month, monday), days = monthDays(month);
    const int previousDays = monthDays(shiftMonth(month, -1));
    std::array<ModernCalendarCell, 42> result{};
    for (size_t index = 0; index < result.size(); ++index) {
        const int day = int(index) - first + 1;
        const bool current = day >= 1 && day <= days;
        result[index] = {day < 1      ? previousDays + day
                         : day > days ? day - days
                                      : day,
                         (int(index) % 7 + (monday ? 1 : 0)) % 7, current || adjacent, current,
                         current && offset == 0 && day == today.day};
    }
    return result;
}

void drawModernCalendar(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
                        const cdsdk::WidgetAppearance& appearance, const cdsdk::Settings& settings,
                        const ModernCalendarLayout& layout, Date today, int offset) {
    if (layout.bounds.width <= 0 || layout.bounds.height <= 0) {
        return;
    }
    const double unit = layout.unit;
    const double detailSize = 12 * unit;
    const bool english = settings.at("language").text == "en";
    const bool dark = darkColor(appearance.surface);
    const uint32_t line = cdsdk::mixColor(appearance.surface, appearance.foreground, .10);
    const uint32_t soft = cdsdk::mixColor(appearance.surface, appearance.accent, dark ? .18 : .09);
    const uint32_t weekend = cdsdk::mixColor(appearance.secondary, dark ? 0xC59D8FFF : 0xA56B5BFF, .75);
    const uint32_t selectedInk = darkColor(appearance.accent) ? 0xFFFFFFFF : 0x14233BFF;
    cdsdk::widgetBackground(canvas, appearance, layout.bounds);
    canvas.box(layout.icon.x, layout.icon.y, layout.icon.width, layout.icon.height, 8 * unit, soft);
    const auto icon = layout.icon;
    controls.icons.paint(canvas, {icon.x + 5 * unit, icon.y + 5 * unit, 15 * unit, 15 * unit}, "calendar-days",
                         appearance.accent);

    const auto month = shiftMonth(today, offset);
    static constexpr std::array<const wchar_t*, 12> names{L"January",   L"February", L"March",    L"April",
                                                          L"May",       L"June",     L"July",     L"August",
                                                          L"September", L"October",  L"November", L"December"};
    const auto name = english ? std::wstring(names[size_t(month.month - 1)]) : std::to_wstring(month.month) + L"月";
    auto font = cdsdk::textStyle(fonts, 17 * unit, false);
    font.weight = cybercanvas::FontWeight::SemiBold;
    const double nameWidth = std::min(canvas.measureText(name, font).width + unit, layout.heading.width - 42 * unit);
    const auto heading = layout.heading;
    label(canvas, fonts, name, {heading.x, heading.y, nameWidth, heading.height}, 17 * unit, appearance.foreground,
          false, true);
    label(canvas, fonts, std::to_wstring(month.year),
          {heading.x + nameWidth + 6 * unit, heading.y + unit, heading.width - nameWidth - 6 * unit, heading.height},
          detailSize, appearance.secondary);
    auto theme = cybercanvas::WidgetTheme::dark();
    theme.foreground = appearance.secondary;
    theme.surface = 0;
    theme.accent = appearance.accent;
    for (size_t index = 0; index < layout.buttons.size(); ++index) {
        cybercanvas::IconButton button(uint32_t(index + 1), layout.buttons[index],
                                       index ? "chevron-right" : "chevron-left");
        button.iconSize = 15 * unit;
        button.draw(canvas, theme, controls.icons.painter(), controls.visual(uint32_t(index + 1)));
    }

    label(canvas, fonts, english ? L"TODAY" : L"今天", layout.todayCaption, detailSize, appearance.accent);
    label(canvas, fonts, std::to_wstring(today.day), layout.todayNumber, 53 * unit, appearance.foreground);
    static constexpr std::array<const wchar_t*, 7> weeks{L"星期日", L"星期一", L"星期二", L"星期三",
                                                         L"星期四", L"星期五", L"星期六"};
    static constexpr std::array<const wchar_t*, 7> englishWeeks{L"Sunday",   L"Monday", L"Tuesday", L"Wednesday",
                                                                L"Thursday", L"Friday", L"Saturday"};
    const auto weekday = size_t((monthStart(today, false) + today.day - 1) % 7);
    label(canvas, fonts, english ? englishWeeks[weekday] : weeks[weekday], layout.todayWeek, detailSize,
          appearance.secondary);
    canvas.rectangle(layout.divider, line);

    static constexpr std::array<const wchar_t*, 7> zh{L"日", L"一", L"二", L"三", L"四", L"五", L"六"};
    static constexpr std::array<const wchar_t*, 7> en{L"Su", L"Mo", L"Tu", L"We", L"Th", L"Fr", L"Sa"};
    const bool monday = settings.at("week_start").text == "monday";
    const auto cells = modernCalendarCells(today, offset, monday, settings.at("adjacent_days").integer != 0);
    const double columnWidth = layout.weekdays.width / 7;
    for (size_t column = 0; column < 7; ++column) {
        const auto day = size_t((column + (monday ? 1 : 0)) % 7);
        label(canvas, fonts, english ? en[day] : zh[day],
              {layout.weekdays.x + column * columnWidth, layout.weekdays.y, columnWidth, layout.weekdays.height},
              10 * unit, day == 0 || day == 6 ? weekend : appearance.secondary, true);
    }
    cybercanvas::CalendarGrid grid{layout.dates, 6};
    for (size_t index = 0; index < cells.size(); ++index) {
        const auto& cell = cells[index];
        if (!cell.visible) {
            continue;
        }
        const auto bounds = grid.cell(index);
        if (cell.today) {
            const double width = std::min(bounds.width, 21 * unit), height = std::min(bounds.height * .93, 17 * unit);
            canvas.box(bounds.x + (bounds.width - width) / 2, bounds.y + (bounds.height - height) / 2, width, height,
                       6 * unit, appearance.accent);
        }
        const uint32_t ink = cell.today      ? selectedInk
                             : !cell.current ? cdsdk::mixColor(appearance.surface, appearance.secondary, .45)
                             : cell.weekday == 0 || cell.weekday == 6 ? weekend
                                                                      : appearance.foreground;
        label(canvas, fonts, std::to_wstring(cell.day), bounds, layout.dateSize, ink, true, cell.today);
    }
}
}  // namespace widgetplugin
