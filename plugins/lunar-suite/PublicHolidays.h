#pragma once

#include <array>
#include <chrono>
#include <string_view>

namespace publicholidays {
enum class Festival {
    NewYear,
    Spring,
    Qingming,
    Labor,
    DragonBoat,
    MidAutumn,
    National,
    King,
    Washington,
    Memorial,
    Juneteenth,
    Independence,
    UsLabor,
    Columbus,
    Veterans,
    Thanksgiving,
    Christmas
};

struct Holiday {
    Festival name = Festival::NewYear;
    std::chrono::sys_days start{}, end{};
};

using Calendar = std::array<Holiday, 7>;
Calendar chinaCalendar(std::chrono::year year);
Holiday nextHoliday(std::chrono::sys_days today, bool unitedStates);
std::wstring_view name(Festival festival, std::string_view language);
}  // namespace publicholidays
