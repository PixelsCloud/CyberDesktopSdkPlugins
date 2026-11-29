#include <sdk/Environment.h>
#include <sdk/Language.h>
#include <sdk/Update.h>
#include <sdk/cpp/Plugin.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/lunar-suite/PublicHolidays.h"
#include "plugins/mechanical-desk/Skin.h"
#include "plugins/mechanical-desk/controllers/productivity/Productivity.h"

namespace mechanicaldesk_productivity {
namespace {
using namespace std::chrono;
using mechanicaldesk::Canvas;

using publicholidays::Calendar;
using publicholidays::Festival;
using publicholidays::Holiday;

std::wstring festivalBadge(Festival festival, std::string_view language) {
    using Badge = std::array<std::wstring_view, 3>;
    constexpr std::array badges{
        Badge{L"元旦", L"元旦", L"NY"}, Badge{L"春节", L"春節", L"SF"}, Badge{L"清明", L"清明", L"QM"},
        Badge{L"五一", L"五一", L"LD"}, Badge{L"端午", L"端午", L"DB"}, Badge{L"中秋", L"中秋", L"MA"},
        Badge{L"国庆", L"國慶", L"ND"},
    };
    static_assert(std::all_of(badges.begin(), badges.end(), [](const Badge& badge) {
        return badge[0].size() == 2 && badge[1].size() == 2 && badge[2].size() == 2;
    }));
    const auto locale = language == "en" ? 2 : language == "zh-TW" ? 1 : 0;
    return std::wstring(badges[static_cast<std::size_t>(festival)][locale]);
}

constexpr double dayCountScale(std::size_t digitCount) {
    return 3. / static_cast<double>(std::max(std::size_t{3}, digitCount));
}

static_assert(dayCountScale(2) == 1 && dayCountScale(3) == 1 && dayCountScale(4) == .75 && dayCountScale(5) == .6);

class HolidayCountdown {
public:
    explicit HolidayCountdown(const CdCreateContext& context) {
        settings.define({{"font_family", CD_SETTING_FONT, 0, 0, "Bahnschrift", 0, 128}});
        environment_.bind(context);
        timer_.bind(context);
        redraw_.bind(context);
        skin_.bind(context);
        skin_.onChange([this] {
            redraw_.invalidate();
        });
        update();
    }

    ~HolidayCountdown() {
        timer_.stop();
        skin_.onChange({});
    }

    cdsdk::Settings settings = defaults(Kind::Countdown, true, false);

    std::vector<uint8_t> saveState() const {
        const auto state = stateBytes({}, Kind::Countdown);
        return {state.begin(), state.end()};
    }

    CdResult restoreState(std::span<const uint8_t> state) {
        Data data;
        return restoreBytes(data, Kind::Countdown, std::string(state.begin(), state.end())) ? CD_OK : CD_ERROR_ARGUMENT;
    }

    void setPaused(bool paused) {
        redraw_.pause(paused);
        skin_.pause(paused);
        if (paused) {
            timer_.stop();
        } else {
            update();
            redraw_.invalidate();
        }
    }

    void layoutChanged(const CdLayout& layout) {
        safe_ = layout.safe_content;
        redraw_.invalidate();
    }

    CdResult render(const CdFrame& frame) {
        redraw_.beginFrame();
        const auto& language = settings.at("language").text;
        const auto family = skin_.font(settings.at("font_family").text);
        const cdsdk::LanguageScope locale(language);
        const year_month_day start{holiday_.start};
        const auto date =
            std::format(L"{:04}-{:02}-{:02}", int(start.year()), unsigned(start.month()), unsigned(start.day()));
        const auto remaining = std::max(days::rep{0}, (holiday_.start - today_).count());
        const bool english = language == "en";
        const auto dayCount = std::to_wstring(remaining);
        const auto duration =
            remaining > 0 ? dayCount + (english ? L" days" : L" 天") : (english ? L"On holiday" : L"假期中");
        const bool okay = skin_.render(frame, safe_, [&](Canvas& canvas) {
            if (!skin_.ready()) {
                return;
            }
            const auto dateArea = skin_.region("date");
            const auto daysArea = skin_.region("days");
            skin_.label(canvas, date, dateArea, dateArea.height * .77, mechanicaldesk::kInk, true, family);
            skin_.label(canvas, duration, daysArea, daysArea.height * .81 * dayCountScale(dayCount.size()),
                        mechanicaldesk::kBrass, true, family);
            const auto nameArea = skin_.region("title");
            if (english) {
                // Consolas comes from the system collection, even with a custom font selected.
                canvas.fontCollection(nullptr);
            }
            skin_.label(canvas, festivalBadge(holiday_.name, language), nameArea, nameArea.height * .74,
                        mechanicaldesk::kIvory, true, english ? L"Consolas" : family);
        });
        return okay ? CD_OK : CD_ERROR_ARGUMENT;
    }

private:
    void update() {
        const sys_time<milliseconds> chinaTime{milliseconds(environment_.snapshot().unix_ms) + hours(8)};
        const auto today = floor<days>(chinaTime);
        if (today != today_) {
            const auto currentYear = year_month_day(today).year();
            if (currentYear != calendarYear_) {
                calendar_ = publicholidays::chinaCalendar(currentYear);
                calendarYear_ = currentYear;
            }
            const auto next = std::find_if(calendar_.begin(), calendar_.end(), [&](const Holiday& candidate) {
                return today <= candidate.end;
            });
            const auto newYear = (currentYear + years(1)) / January / 1;
            holiday_ =
                next != calendar_.end() ? *next : Holiday{Festival::NewYear, sys_days{newYear}, sys_days{newYear}};
            today_ = today;
            redraw_.invalidate();
        }
        const auto untilMidnight = duration_cast<milliseconds>(today + days(1) - chinaTime).count();
        if (timer_.replace(uint32_t(std::clamp(untilMidnight, int64_t{16}, int64_t{3600000})), tick, this) != CD_OK) {
            throw std::runtime_error("Cannot schedule holiday countdown");
        }
    }

    static void CD_CALL tick(void* user, uint64_t) noexcept {
        auto& self = *static_cast<HolidayCountdown*>(user);
        try {
            self.update();
        } catch (...) {
            self.timer_.stop();
        }
    }

    mechanicaldesk::Skin skin_;
    cdsdk::Environment environment_;
    cdsdk::Timer timer_;
    cdsdk::RedrawRequests redraw_;
    CdRect safe_{};
    Calendar calendar_{};
    year calendarYear_{};
    sys_days today_ = sys_days::min();
    Holiday holiday_{};
};
}  // namespace

CdResult createHolidayCountdown(const CdCreateContext* context, CdInstanceApi* output, uint32_t size) {
    CdPluginApi api{};
    const auto result = cdsdk::PluginAdapter<HolidayCountdown>::query(CD_PLUGIN_ABI_VERSION, &api, sizeof(api),
                                                                      context->plugin_id, "1.0.0");
    return result == CD_OK ? api.create(context, output, size) : result;
}
}  // namespace mechanicaldesk_productivity
