#include "plugins/lunar-suite/ModernLunar.h"

#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Language.h>
#include <sdk/Settings.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "plugins/lunar-suite/Lunar.h"

namespace lunarplugin {
namespace {
using cybercanvas::Rect;

double brightness(uint32_t color) {
    return .2126 * (color >> 24) + .7152 * ((color >> 16) & 255) + .0722 * ((color >> 8) & 255);
}

std::wstring lunarDate(const Lunar& value, bool english) {
    if (english) {
        return L"Lunar " + std::to_wstring(value.month) + L"/" + std::to_wstring(value.day) +
               (value.leap ? L" (leap)" : L"");
    }
    const auto month = value.leap && cdsdk::currentUiLanguage == cdsdk::UiLanguage::Traditional
                           ? L"閏" + cdsdk::displayText(value.monthName.substr(1))
                           : cdsdk::displayText(value.monthName);
    return month + cdsdk::displayText(value.dayName);
}

std::wstring weekdayName(Date date, bool english) {
    constexpr const wchar_t* zh[]{L"星期日", L"星期一", L"星期二", L"星期三", L"星期四", L"星期五", L"星期六"};
    constexpr const wchar_t* en[]{L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"};
    return cdsdk::displayText(english ? en[weekday(date)] : zh[weekday(date)]);
}

cybercanvas::Label label(cdsdk::Canvas& canvas, const std::wstring& value, double size, Rect bounds, uint32_t color,
                         bool centered = true, bool bold = false) {
    cybercanvas::TextStyle font;
    font.family = canvas.selectedFont();
    font.locale = cdsdk::drawingLocale();
    font.size = size;
    font.align = centered ? cybercanvas::TextAlign::Center : cybercanvas::TextAlign::Start;
    font.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    font.tabularFigures = true;
    cybercanvas::Label result{bounds, cdsdk::displayText(value), std::move(font), color};
    result.fit = true;
    result.minimumSize = std::min(size, 8.0);
    return result;
}

}  // namespace

ModernLunarLayout modernLunarLayout(Spec spec, double width, double height) {
    ModernLunarLayout result;
    const bool monthly = spec.rows >= 4;
    const double referenceWidth = monthly ? 308 : 148;
    const double referenceHeight = spec.rows == 1 ? 88 : monthly ? 388 : 188;
    const double s = std::clamp(std::min(width / referenceWidth, height / referenceHeight), .5, 1.6);
    result.scale = s;
    if (spec.rows == 1) {
        result.caption = {12 * s, 8 * s, width - 24 * s, 14 * s};
        result.lunar = {12 * s, 26 * s, width - 24 * s, 29 * s};
        result.footer = {12 * s, height - 27 * s, width - 24 * s, 17 * s};
        return result;
    }
    if (!monthly) {
        result.header = {31 * s, 9 * s, width - 62 * s, 24 * s};
        result.previous = {5 * s, 9 * s, 24 * s, 24 * s};
        result.next = {width - 29 * s, 9 * s, 24 * s, 24 * s};
        result.day = {12 * s, 42 * s, width - 24 * s, height * .43};
        result.weekday = {12 * s, height - 67 * s, width - 24 * s, 20 * s};
        result.separator = height - 44 * s;
        result.lunar = {12 * s, height - 39 * s, width - 24 * s, 26 * s};
        result.special = {12 * s, height - 18 * s, width - 24 * s, 13 * s};
        return result;
    }
    result.header = {16 * s, 10 * s, width - 94 * s, 30 * s};
    result.previous = {width - 69 * s, 11 * s, 25 * s, 26 * s};
    result.next = {width - 39 * s, 11 * s, 25 * s, 26 * s};
    result.weekday = {14 * s, 51 * s, width - 28 * s, 22 * s};
    result.dates = {14 * s, 78 * s, width - 28 * s, height - 132 * s};
    result.separator = height - 46 * s;
    result.lunar = {16 * s, height - 37 * s, width - 96 * s, 27 * s};
    result.today = {width - 63 * s, height - 37 * s, 47 * s, 26 * s};
    return result;
}

struct ModernLunar::Impl {
    Date selected{};
    Lunar selectedLunar;
    bool hasSelected = false;
    Date monthDate{};
    bool hasMonth = false, monday = true;
    Month month;
    std::array<Lunar, 42> lunar;

    const Lunar& selection(Date date) {
        if (!hasSelected || date != selected) {
            selected = date;
            selectedLunar = convert(date);
            hasSelected = true;
        }
        return selectedLunar;
    }

    void prepareMonth(Date date, bool mondayStart) {
        if (hasMonth && monthDate.year == date.year && monthDate.month == date.month && monday == mondayStart) {
            return;
        }
        monthDate = date;
        monday = mondayStart;
        month = monthGrid(date, mondayStart);
        for (size_t index = 0; index < month.dates.size(); ++index) {
            lunar[index] = valid(month.dates[index]) ? convert(month.dates[index]) : Lunar{};
        }
        hasMonth = true;
    }
};

ModernLunar::ModernLunar() : impl_(std::make_unique<Impl>()) {}

ModernLunar::~ModernLunar() = default;

void ModernLunar::paint(cdsdk::Canvas& canvas, cdsdk::Controls& controls, Spec spec, const cdsdk::Settings& settings,
                        View view, double width, double height) {
    auto appearance = cdsdk::widgetAppearance(settings);
    const auto layout = modernLunarLayout(spec, width, height);
    const double s = layout.scale;
    const bool english = settings.at("language").text == "en";
    const bool dark = brightness(appearance.surface) < 140;
    const auto onAccent = brightness(appearance.accent) > 150 ? 0x202226FFu : 0xFFFFFFFFu;
    const auto divider = cdsdk::mixColor(appearance.surface, appearance.foreground, dark ? .16 : .12);
    const auto tint = cdsdk::mixColor(appearance.surface, appearance.accent, dark ? .22 : .12);
    const auto& selected = impl_->selection(view.selected);
    const auto special = selected.festival.empty() ? selected.term : selected.festival;
    canvas.selectFont(settings.at("font_family").text);
    cdsdk::widgetBackground(canvas, appearance, {0, 0, width, height});
    if (appearance.background) {
        canvas.ink(divider);
        const float radius = float(std::clamp(appearance.radius, 0., std::min(width, height) * .25));
        canvas.target->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(.4f, .4f, float(width - .4), float(height - .4)), radius, radius),
            canvas.brush.Get(), .65f);
    }
    if (spec.rows == 1) {
        canvas.box(layout.caption.x, layout.caption.y + 3 * s, 2.2 * s, 9 * s, s, appearance.accent);
        auto caption = layout.caption;
        caption.x += 8 * s;
        caption.width -= 8 * s;
        label(canvas, english ? L"Lunar" : L"农历", 10 * s, caption, appearance.secondary, false).draw(canvas);
        label(canvas, lunarDate(selected, english), 24 * s, layout.lunar, appearance.foreground, false, true)
            .draw(canvas);
        const auto date = std::to_wstring(view.selected.month) + (english ? L"/" : L"月") +
                          std::to_wstring(view.selected.day) + (english ? L"" : L"日");
        label(canvas, date + L"  " + (special.empty() ? weekdayName(view.selected, english) : special), 11 * s,
              layout.footer, appearance.secondary, false)
            .draw(canvas);
        return;
    }
    const auto title = std::to_wstring(view.selected.year) + (english ? L"-" : L"年") +
                       std::to_wstring(view.selected.month) + (english ? L"" : L"月");
    label(canvas, title, (spec.rows >= 4 ? 18 : 13) * s, layout.header, appearance.foreground, spec.rows < 4, true)
        .draw(canvas);
    auto theme = dark ? cybercanvas::WidgetTheme::dark() : cybercanvas::WidgetTheme::light();
    theme.surface = 0;
    theme.foreground = appearance.foreground;
    theme.accent = appearance.accent;
    theme.onAccent = onAccent;
    theme.track = tint;
    for (uint32_t id : {1u, 2u}) {
        cybercanvas::IconButton button(id, id == 1 ? layout.previous : layout.next,
                                       id == 1 ? "chevron-left" : "chevron-right");
        button.iconSize = 16 * s;
        button.enabled = shiftMonth(view.selected, id == 1 ? -1 : 1) != view.selected;
        button.draw(canvas, theme, controls.icons.painter(), controls.visual(id));
    }
    if (spec.rows < 4) {
        cybercanvas::TextStyle font;
        font.family = canvas.selectedFont();
        font.locale = cdsdk::drawingLocale();
        font.size = 70 * s;
        font.align = cybercanvas::TextAlign::Center;
        font.weight = cybercanvas::FontWeight::SemiBold;
        font.tabularFigures = true;
        static const std::array<std::wstring, 1> references{L"88"};
        const auto number = canvas.fitTextInk(std::to_wstring(view.selected.day), font, layout.day, references);
        canvas.ink(appearance.accent);
        canvas.target->DrawTextLayout(D2D1::Point2F(float(number.origin.x), float(number.origin.y)),
                                      number.layout.Get(), canvas.brush.Get());
        label(canvas, weekdayName(view.selected, english), 12 * s, layout.weekday, appearance.secondary).draw(canvas);
        canvas.line(12 * s, layout.separator, width - 12 * s, layout.separator, divider, .7);
        auto lunar = layout.lunar;
        if (!special.empty()) {
            lunar.height = 20 * s;
        }
        label(canvas, lunarDate(selected, english), 16 * s, lunar, appearance.foreground, true, true).draw(canvas);
        if (!special.empty()) {
            label(canvas, special, 10 * s, layout.special, appearance.accent).draw(canvas);
        }
        return;
    }
    impl_->prepareMonth(view.selected, settings.at("week_start").text == "monday");
    constexpr const wchar_t* zh[]{L"日", L"一", L"二", L"三", L"四", L"五", L"六"};
    constexpr const wchar_t* en[]{L"Su", L"Mo", L"Tu", L"We", L"Th", L"Fr", L"Sa"};
    const double cellWidth = layout.weekday.width / 7;
    for (int column = 0; column < 7; ++column) {
        const int day = (column + (impl_->monday ? 1 : 0)) % 7;
        label(canvas, english ? en[day] : zh[day], 12 * s,
              {layout.weekday.x + column * cellWidth, layout.weekday.y, cellWidth, layout.weekday.height},
              day == 0 || day == 6 ? appearance.accent : appearance.secondary)
            .draw(canvas);
    }
    const cybercanvas::CalendarGrid grid{layout.dates, size_t(impl_->month.rows)};
    for (size_t index = 0; index < size_t(impl_->month.rows * 7); ++index) {
        const auto date = impl_->month.dates[index];
        const bool current = date.year == view.selected.year && date.month == view.selected.month;
        if (!valid(date) || (!current && !settings.at("adjacent_days").integer)) {
            continue;
        }
        const auto& lunar = impl_->lunar[index];
        const auto cell = grid.cell(index);
        const bool chosen = date == view.selected;
        const bool weekend = weekday(date) == 0 || weekday(date) == 6;
        const auto faded = cdsdk::mixColor(appearance.surface, appearance.secondary, .56);
        const auto dayColor = chosen     ? onAccent
                              : !current ? faded
                              : weekend  ? appearance.accent
                                         : appearance.foreground;
        const auto detailColor = chosen                                           ? onAccent
                                 : !current                                       ? faded
                                 : !lunar.festival.empty() || !lunar.term.empty() ? appearance.accent
                                                                                  : appearance.secondary;
        const double blockHeight = std::min(cell.height - 4 * s, 38 * s);
        const double top = cell.y + (cell.height - blockHeight) / 2;
        cybercanvas::CalendarCell item;
        item.bounds = cell;
        item.selected = chosen;
        item.today = date == view.current;
        item.current = current;
        item.highlight = {cell.x + 3 * s, top, cell.width - 6 * s, blockHeight};
        item.radius = 7 * s;
        item.selection = appearance.accent;
        item.todayColor = tint;
        item.day = label(canvas, std::to_wstring(date.day), 14 * s, {cell.x, top + 2 * s, cell.width, 19 * s}, dayColor,
                         true, chosen);
        item.detail =
            label(canvas,
                  english && lunar.festival.empty() && lunar.term.empty() ? std::to_wstring(lunar.day) : lunar.label(),
                  10 * s, {cell.x, top + 21 * s, cell.width, 15 * s}, detailColor);
        item.draw(canvas);
    }
    canvas.line(16 * s, layout.separator, width - 16 * s, layout.separator, divider, .7);
    canvas.box(layout.lunar.x, layout.lunar.y + 7 * s, 2.2 * s, 13 * s, s, appearance.accent);
    auto footer = layout.lunar;
    footer.x += 9 * s;
    footer.width -= 9 * s;
    label(canvas, lunarDate(selected, english), 16 * s, footer, appearance.foreground, false, true).draw(canvas);
    const auto visual = controls.visual(4);
    canvas.box(layout.today.x, layout.today.y, layout.today.width, layout.today.height, 6 * s,
               cdsdk::mixColor(tint, appearance.accent,
                               visual.pressed   ? .22
                               : visual.hovered ? .10
                                                : 0));
    label(canvas, english ? L"Today" : L"今天", 12 * s, layout.today, appearance.accent, true, true).draw(canvas);
}

void ModernLunar::syncInput(cdsdk::Controls& controls, Spec spec, const cdsdk::Settings& settings, View view,
                            CdRect safe) {
    std::vector<cdsdk::Controls::Item> items;
    const auto layout = modernLunarLayout(spec, safe.width, safe.height);
    if (spec.rows == 1) {
        items.push_back({3, {0, 0, safe.width, safe.height}, "Today"});
    } else {
        items = {{1, layout.previous, "Previous month", shiftMonth(view.selected, -1) != view.selected},
                 {2, layout.next, "Next month", shiftMonth(view.selected, 1) != view.selected},
                 {3, layout.header, "Today"}};
        if (spec.rows >= 4) {
            items.push_back({4, layout.today, "Today"});
            impl_->prepareMonth(view.selected, settings.at("week_start").text == "monday");
            const cybercanvas::CalendarGrid grid{layout.dates, size_t(impl_->month.rows)};
            for (size_t index = 0; index < size_t(impl_->month.rows * 7); ++index) {
                const auto day = impl_->month.dates[index];
                if (valid(day) && (day.month == view.selected.month || settings.at("adjacent_days").integer)) {
                    items.push_back(
                        {uint32_t(100 + index), grid.cell(index),
                         std::to_string(day.year) + "-" + std::to_string(day.month) + "-" + std::to_string(day.day)});
                }
            }
        }
    }
    controls.items(std::move(items), {safe.x, safe.y});
}

}  // namespace lunarplugin
