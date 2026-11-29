#include "plugins/lunar-suite/PublicHolidays.h"

#include <sxtwl.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace publicholidays {
using namespace std::chrono;

namespace {
constexpr Holiday holiday(Festival name, year_month_day start, year_month_day end) {
    return {name, sys_days{start}, sys_days{end}};
}

// General Office of the State Council, notices 2025 No. 7 and 2026 No. 10.
// https://www.gov.cn/zhengce/zhengceku/202511/content_7047091.htm
// https://www.gov.cn/zhengce/content/202611/content_7085101.htm
constexpr Calendar kCalendar2026{
    holiday(Festival::NewYear, 2026y / January / 1, 2026y / January / 3),
    holiday(Festival::Spring, 2026y / February / 15, 2026y / February / 23),
    holiday(Festival::Qingming, 2026y / April / 4, 2026y / April / 6),
    holiday(Festival::Labor, 2026y / May / 1, 2026y / May / 5),
    holiday(Festival::DragonBoat, 2026y / June / 19, 2026y / June / 21),
    holiday(Festival::MidAutumn, 2026y / September / 25, 2026y / September / 27),
    holiday(Festival::National, 2026y / October / 1, 2026y / October / 7),
};

constexpr Calendar kCalendar2027{
    holiday(Festival::NewYear, 2027y / January / 1, 2027y / January / 3),
    holiday(Festival::Spring, 2027y / February / 5, 2027y / February / 13),
    holiday(Festival::Qingming, 2027y / April / 3, 2027y / April / 5),
    holiday(Festival::Labor, 2027y / May / 1, 2027y / May / 5),
    holiday(Festival::DragonBoat, 2027y / June / 9, 2027y / June / 9),
    holiday(Festival::MidAutumn, 2027y / September / 15, 2027y / September / 15),
    holiday(Festival::National, 2027y / October / 1, 2027y / October / 7),
};

sys_days lunarDate(year y, uint8_t m, int d) {
    const std::unique_ptr<Day> result(sxtwl::fromLunar(int(y), m, d));
    return sys_days{year{result->getSolarYear()} / result->getSolarMonth() / result->getSolarDay()};
}

sys_days qingmingDate(year y) {
    constexpr uint8_t qingming = 7;  // sxtwl enumerates the solar terms from the winter solstice.
    for (int day = 3; day <= 6; ++day) {
        const std::unique_ptr<Day> result(sxtwl::fromSolar(int(y), 4, day));
        if (result->hasJieQi() && result->getJieQi() == qingming) {
            return sys_days{y / April / day};
        }
    }
    throw std::runtime_error("Chinese calendar did not return Qingming");
}

}  // namespace

Calendar chinaCalendar(year y) {
    if (y == 2026y) {
        return kCalendar2026;
    }
    if (y == 2027y) {
        return kCalendar2027;
    }

    // The statutory dates remain available offline when an annual adjustment
    // notice is unavailable. https://app.www.gov.cn/govdata/gov/202411/12/521605/article.html
    const auto spring = lunarDate(y, 1, 1);
    const auto qingming = qingmingDate(y);
    const auto dragonBoat = lunarDate(y, 5, 5);
    const auto midAutumn = lunarDate(y, 8, 15);
    Calendar holidays{holiday(Festival::NewYear, y / January / 1, y / January / 1),
                      Holiday{Festival::Spring, spring - days(1), spring + days(2)},
                      Holiday{Festival::Qingming, qingming, qingming},
                      holiday(Festival::Labor, y / May / 1, y / May / 2),
                      Holiday{Festival::DragonBoat, dragonBoat, dragonBoat},
                      Holiday{Festival::MidAutumn, midAutumn, midAutumn},
                      holiday(Festival::National, y / October / 1, y / October / 3)};
    std::stable_sort(holidays.begin(), holidays.end(), [](const Holiday& a, const Holiday& b) {
        return a.start < b.start;
    });
    return holidays;
}

namespace {
// US Office of Personnel Management, nationwide federal holidays (standard Monday-Friday workweek).
// https://www.opm.gov/policy-data-oversight/pay-leave/federal-holidays/
sys_days observed(sys_days day) {
    const weekday wd{day};
    return wd == Saturday ? day - days{1} : wd == Sunday ? day + days{1} : day;
}

std::array<Holiday, 11> usCalendar(year y) {
    const auto single = [](Festival name, sys_days day) {
        return Holiday{name, day, day};
    };
    return {single(Festival::NewYear, observed(y / January / 1)),
            single(Festival::King, y / January / Monday[3]),
            single(Festival::Washington, y / February / Monday[3]),
            single(Festival::Memorial, y / May / Monday[last]),
            single(Festival::Juneteenth, observed(y / June / 19)),
            single(Festival::Independence, observed(y / July / 4)),
            single(Festival::UsLabor, y / September / Monday[1]),
            single(Festival::Columbus, y / October / Monday[2]),
            single(Festival::Veterans, observed(y / November / 11)),
            single(Festival::Thanksgiving, y / November / Thursday[4]),
            single(Festival::Christmas, observed(y / December / 25))};
}
}  // namespace

Holiday nextHoliday(sys_days today, bool unitedStates) {
    const auto year = year_month_day{today}.year();
    const auto next = [today, year](auto calendar) {
        const auto current = calendar(year);
        const auto found = std::find_if(current.begin(), current.end(), [today](const Holiday& h) {
            return today <= h.end;
        });
        return found == current.end() ? calendar(year + years{1}).front() : *found;
    };
    return unitedStates ? next(usCalendar) : next(chinaCalendar);
}

std::wstring_view name(Festival festival, std::string_view language) {
    constexpr std::array<std::array<std::wstring_view, 3>, 17> names{
        {{L"元旦", L"元旦", L"New Year"},
         {L"春节", L"春節", L"Spring Festival"},
         {L"清明节", L"清明節", L"Qingming"},
         {L"劳动节", L"勞動節", L"Labor Day"},
         {L"端午节", L"端午節", L"Dragon Boat"},
         {L"中秋节", L"中秋節", L"Mid-Autumn"},
         {L"国庆节", L"國慶節", L"National Day"},
         {L"马丁·路德·金日", L"馬丁·路德·金日", L"MLK Day"},
         {L"华盛顿诞辰", L"華盛頓誕辰", L"Washington’s Birthday"},
         {L"阵亡将士纪念日", L"陣亡將士紀念日", L"Memorial Day"},
         {L"六月节", L"六月節", L"Juneteenth"},
         {L"独立日", L"獨立日", L"Independence Day"},
         {L"劳工节", L"勞工節", L"Labor Day"},
         {L"哥伦布日", L"哥倫布日", L"Columbus Day"},
         {L"退伍军人节", L"退伍軍人節", L"Veterans Day"},
         {L"感恩节", L"感恩節", L"Thanksgiving"},
         {L"圣诞节", L"聖誕節", L"Christmas"}}};
    return names.at(static_cast<std::size_t>(festival))[language == "en" ? 2 : language == "zh-TW" ? 1 : 0];
}
}  // namespace publicholidays
