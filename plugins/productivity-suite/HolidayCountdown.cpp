#include "plugins/productivity-suite/HolidayCountdown.h"

#include <algorithm>
#include <format>

#include "plugins/lunar-suite/PublicHolidays.h"
#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
void resolveHoliday(Data& data, const cdsdk::Settings& settings, std::chrono::sys_days today) {
    const auto& mode = settings.at("holiday_calendar").text;
    const bool customEvent = settings.at("title").text != "下个假期" || settings.at("date").text != "2027-01-01" ||
                             settings.at("annual").integer != 0;
    if (mode == "custom" || (mode == "auto" && customEvent)) {
        data.holidayTitle.clear();
        data.holidayDate.clear();
        return;
    }
    const auto& language = settings.at("language").text;
    const auto holiday = publicholidays::nextHoliday(today, mode == "us" || (mode == "auto" && language == "en"));
    data.holidayTitle = publicholidays::name(holiday.name, language);
    data.holidayDate = std::format("{:%F}", holiday.start);
    data.days = std::max<int64_t>(0, (holiday.start - today).count());
}
}  // namespace productivity
