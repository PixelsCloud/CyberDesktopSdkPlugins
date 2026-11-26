#include <algorithm>
#include <cmath>
#include <cwchar>
#include <stdexcept>

#include "plugins/mechanical-calendar/Calendar.h"

namespace mechanicalcalendar {
cdsdk::Settings defaults() {
    return {{{"week_start", CD_SETTING_CHOICE, 0, 0, "monday", 0, 0, {"monday", "sunday"}},
             {"accent", CD_SETTING_COLOR, 0xf0c77eff},
             {"weekday_color", CD_SETTING_COLOR, 0xffefdbff},
             {"weekend_color", CD_SETTING_COLOR, 0xe9a16eff},
             {"tile_color", CD_SETTING_COLOR, 0x242626ff},
             {"adjacent_days", CD_SETTING_TOGGLE, 0},
             {"font_family", CD_SETTING_FONT, 0, 0, "Microsoft YaHei", 0, 128},
             {"language", CD_SETTING_CHOICE, 0, 0, "zh-CN", 0, 0, {"zh-CN", "zh-TW", "en"}},
             {"reduced_motion", CD_SETTING_TOGGLE, 0}}};
}

Date localDate(CdEnvironmentSnapshot snapshot) {
    const auto time = cdsdk::Environment::localTime(snapshot);
    return {time.tm_year + 1900, time.tm_mon + 1, time.tm_mday};
}

Month month(Date today, int offset, bool monday) {
    if (today.year < 1601 || today.year > 9999 || today.month < 1 || today.month > 12 || today.day < 1 ||
        today.day > widgetplugin::monthDays(today) || offset < -1200 || offset > 1200) {
        throw std::invalid_argument("Invalid calendar date or offset");
    }
    Month result;
    result.today = today;
    result.date = widgetplugin::shiftMonth({today.year, today.month, 1}, offset);
    result.monday = monday;
    result.days = unsigned(widgetplugin::monthDays(result.date));
    result.start = unsigned(widgetplugin::monthStart(result.date, monday));
    result.weeks = (result.start + result.days + 6) / 7;
    const auto previous = widgetplugin::shiftMonth(result.date, -1), next = widgetplugin::shiftMonth(result.date, 1);
    const int previousDays = widgetplugin::monthDays(previous);
    for (unsigned i = 0; i < result.cells.size(); ++i) {
        const int day = int(i) - int(result.start) + 1;
        const bool current = day >= 1 && day <= int(result.days);
        const Date date = current   ? Date{result.date.year, result.date.month, day}
                          : day < 1 ? Date{previous.year, previous.month, previousDays + day}
                                    : Date{next.year, next.month, day - int(result.days)};
        const auto weekday = (i + (monday ? 1 : 0)) % 7;
        result.cells[i] = {date, current, current && date == today, weekday == 0 || weekday == 6};
    }
    return result;
}

std::wstring headerDigits(Date date) {
    wchar_t text[16]{};
    std::swprintf(text, std::size(text), L"%04d%02d", date.year, date.month);
    return text;
}

namespace {
constexpr double kWeekdayRowUnits = .72;
}

Geometry arrange(double width, double height, unsigned weeks) {
    Geometry g;
    constexpr cybercanvas::Rect plate{22, 20, 1561, 935};
    constexpr double inset = 6.25;
    g.scale = std::max(.001, std::min((width - 2 * inset) / plate.width, (height - 2 * inset) / plate.height));
    const double x = (width - plate.width * g.scale) / 2 - plate.x * g.scale;
    const double y = (height - plate.height * g.scale) / 2 - plate.y * g.scale;
    const auto map = [&](cybercanvas::Rect r) {
        return cybercanvas::Rect{x + r.x * g.scale, y + r.y * g.scale, r.width * g.scale, r.height * g.scale};
    };
    g.body = map(plate);
    g.grid = map({168, 285, 1263, 593});
    for (unsigned i = 0; i < 6; ++i) {
        constexpr double centers[]{283, 381, 480, 580, 814, 914};
        g.wheels[i] = map({centers[i] - 35, 133, 70, 87});
    }
    g.yearLabel = map({666, 133, 72, 87});
    g.monthLabel = map({995, 133, 57, 87});
    g.buttons = {map({1153, 134, 103, 87}), map({1291, 134, 101, 87})};
    g.columnWidth = g.grid.width / 7;
    g.rowHeight = g.grid.height / (std::clamp(weeks, 4u, 6u) + kWeekdayRowUnits);
    return g;
}

cybercanvas::Rect Geometry::cell(unsigned column, unsigned row) const {
    const double weekdayHeight = rowHeight * kWeekdayRowUnits;
    const double x = grid.x + column * columnWidth;
    if (row == 0) {
        return {x, grid.y, columnWidth, weekdayHeight};
    }
    return {x, grid.y + weekdayHeight + (row - 1) * rowHeight, columnWidth, rowHeight};
}

unsigned buttonAt(const Geometry& geometry, cybercanvas::Point point) {
    for (unsigned i = 0; i < geometry.buttons.size(); ++i) {
        const auto& r = geometry.buttons[i];
        if (point.x >= r.x && point.x < r.x + r.width && point.y >= r.y && point.y < r.y + r.height) {
            return i + 1;
        }
    }
    return 0;
}
}  // namespace mechanicalcalendar
