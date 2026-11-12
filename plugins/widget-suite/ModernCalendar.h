#pragma once

#include <CyberCanvas/Types.h>

#include <array>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
struct WidgetAppearance;
}  // namespace cdsdk

namespace widgetplugin {
struct Date;

struct ModernCalendarLayout {
    cybercanvas::Rect bounds, icon, heading, todayCaption, todayNumber, todayWeek, divider, weekdays, dates;
    std::array<cybercanvas::Rect, 2> buttons;
    double unit = 1, dateSize = 11;
};

struct ModernCalendarCell {
    int day = 0, weekday = 0;
    bool visible = false, current = false, today = false;
};

ModernCalendarLayout arrangeModernCalendar(double width, double height);
std::array<ModernCalendarCell, 42> modernCalendarCells(Date today, int offset, bool monday, bool adjacent);
void drawModernCalendar(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
                        const cdsdk::WidgetAppearance& appearance, const cdsdk::Settings& settings,
                        const ModernCalendarLayout& layout, Date today, int offset);
}  // namespace widgetplugin
