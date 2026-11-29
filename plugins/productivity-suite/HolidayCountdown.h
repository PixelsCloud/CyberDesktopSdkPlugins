#pragma once
#include <chrono>

namespace cdsdk {
class Settings;
}

namespace productivity {
struct Data;
void resolveHoliday(Data& data, const cdsdk::Settings& settings, std::chrono::sys_days today);
}  // namespace productivity
