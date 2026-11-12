#include <Windows.h>
#include <sdk/Appearance.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <thread>

#include "plugins/productivity-suite/ModernCountdown.h"
#include "plugins/productivity-suite/ModernTimer.h"
#include "plugins/productivity-suite/Productivity.h"
using namespace productivity;

namespace {
int checks = 0;

void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}

struct Host {
    int redraws = 0;
    uint64_t next = 0;
    std::map<uint64_t, std::pair<CdTimerCallback, void*>> timers;
    CdSystemCallback system = nullptr;
    uint64_t systemToken = 0;
    void* systemUser = nullptr;
};

void CD_CALL redraw(void* p) {
    ++static_cast<Host*>(p)->redraws;
}

CdResult CD_CALL timer(void* p, uint32_t, CdTimerCallback cb, void* user, uint64_t* out) {
    auto& h = *static_cast<Host*>(p);
    *out = ++h.next;
    h.timers[*out] = {cb, user};
    return CD_OK;
}

CdResult CD_CALL system(void* p, uint32_t, CdSystemCallback cb, void* user, uint64_t* out) {
    auto& h = *static_cast<Host*>(p);
    h.system = cb;
    h.systemUser = user;
    *out = ++h.next;
    h.systemToken = *out;
    return CD_OK;
}

void CD_CALL unsubscribe(void* p, uint64_t id) {
    auto& h = *static_cast<Host*>(p);
    h.timers.erase(id);
    if (id == h.systemToken) {
        h.system = nullptr;
        h.systemUser = nullptr;
        h.systemToken = 0;
    }
}

CdHostApi services{sizeof(CdHostApi), CD_PLUGIN_ABI_VERSION, redraw, nullptr, system, nullptr, unsubscribe, timer};

struct Native {
    Host host;
    CdInstanceApi api{};

    Native(Spec spec) {
        CdCreateContext c{sizeof(c), CD_PLUGIN_ABI_VERSION, spec.id, "test-instance", "", &services, &host};
        check(create(spec, &c, &api, sizeof(api)) == CD_OK, "create");
    }

    ~Native() {
        if (api.instance)
            api.destroy(api.instance);
    }

    std::string save() {
        uint64_t size = 0;
        check(api.save_state(api.instance, nullptr, 0, &size) == CD_OK, "state size");
        std::string bytes(size, ' ');
        check(api.save_state(api.instance, reinterpret_cast<uint8_t*>(bytes.data()), size, &size) == CD_OK,
              "state copy");
        return bytes;
    }

    void click(double x, double y) {
        CdInput e{sizeof(e), CD_INPUT_PRESS, CD_BUTTON_LEFT, 0, x, y, 0};
        api.input(api.instance, &e);
        e.kind = CD_INPUT_RELEASE;
        e.buttons = 0;
        api.input(api.instance, &e);
    }

    void layout(int w, int h) {
        CdLayout l{};
        l.struct_size = sizeof(l);
        l.logical_width = w;
        l.logical_height = h;
        l.safe_content = {0, 0, double(w), double(h)};
        l.device_pixel_ratio = 1;
        api.layout_changed(api.instance, &l);
    }
};

void timerVisualChecks() {
    const Spec spec{"com.cyberdesktop.timer.2x2", Kind::Timer, 2, 2};
    Renderer renderer;
    int renders = 0;
    for (int cell : {72, 80, 88}) {
        const int w = cell * 2, h = cell * 5 / 2;
        const CdRect safe{6, 6, double(w - 12), double(h - 12)};
        const auto layout = modernTimerLayout(safe.width, safe.height);
        check(layout.dial.y + layout.dial.height + 2 * layout.scale <= layout.start.y,
              "Dial and button row must not overlap");
        check(layout.reset.x + layout.reset.width <= safe.width && layout.start.y + layout.start.height <= safe.height,
              "Button group remains inside panel");
        check(std::abs((layout.start.x + layout.reset.x + layout.reset.width) / 2 - safe.width / 2) < .01,
              "Button group centered");
        for (double dpi : {1., 1.5, 2.}) {
            std::vector<uint8_t> pixels(size_t(w * dpi) * size_t(h * dpi) * 4);
            CdFrame frame{sizeof(frame),
                          uint32_t(w * dpi),
                          uint32_t(h * dpi),
                          uint32_t(w * dpi) * 4,
                          pixels.size(),
                          pixels.data(),
                          dpi};
            for (int mode : {0, 1, 2}) {
                const auto colors =
                    mode == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(mode == 1);
                auto settings = defaults(Kind::Timer);
                settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                                 {"background_fill",
                                  CD_SETTING_CHOICE,
                                  0,
                                  0,
                                  colors.gradient ? "linear" : "solid",
                                  0,
                                  0,
                                  {"solid", "linear"}},
                                 {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd},
                                 {"foreground", CD_SETTING_COLOR, colors.foreground},
                                 {"secondary", CD_SETTING_COLOR, colors.secondary},
                                 {"accent", CD_SETTING_COLOR, colors.accent}});
                for (int state = 0; state < 5; ++state) {
                    constexpr int64_t remaining[]{1500, 1122, 300, 0, 10800};
                    Data data;
                    data.remaining = remaining[state];
                    data.running = state == 1;
                    data.resting = state == 2;
                    data.finished = state == 3;
                    if (state == 4) {
                        const CdSettingValue english{sizeof(english), CD_SETTING_CHOICE, "language", 0, 0, "en"};
                        check(settings.apply(&english, 1) == CD_OK, "English timer setting");
                    }
                    check(renderer.render(spec, settings, data, frame, safe), "Timer DPI/theme/state render");
                    bool margins = true, premultiplied = true;
                    for (uint32_t y = 0; y < frame.height; ++y) {
                        for (uint32_t x = 0; x < frame.width; ++x) {
                            const auto* pixel = pixels.data() + size_t(y) * frame.stride + x * 4;
                            premultiplied &= pixel[0] <= pixel[3] && pixel[1] <= pixel[3] && pixel[2] <= pixel[3];
                            if (x < 6 * dpi || y < 6 * dpi || x >= frame.width - 6 * dpi ||
                                y >= frame.height - 6 * dpi) {
                                margins &= pixel[3] <= 90 && pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0;
                            }
                        }
                    }
                    check(premultiplied, "Timer premultiplied output");
                    check(margins, "Only faint neutral shadow may enter four six-pixel margins");
                    const auto alpha = [&](uint32_t x, uint32_t y) {
                        return pixels[size_t(y) * frame.stride + x * 4 + 3];
                    };
                    check(alpha(uint32_t(6 * dpi), frame.height / 2) > 200 &&
                              alpha(frame.width - uint32_t(6 * dpi) - 1, frame.height / 2) > 200 &&
                              alpha(frame.width / 2, uint32_t(6 * dpi)) > 200 &&
                              alpha(frame.width / 2, frame.height - uint32_t(6 * dpi) - 1) > 200,
                          "All four panel edges start exactly six logical pixels from tile");
                    int left = int(frame.width), right = -1;
                    bool contained = true;
                    for (int y = int((safe.y + layout.time.y - 3) * dpi);
                         y < int((safe.y + layout.time.y + layout.time.height + 3) * dpi); ++y) {
                        for (int x = int((safe.x + layout.time.x - 3) * dpi);
                             x < int((safe.x + layout.time.x + layout.time.width + 3) * dpi); ++x) {
                            const auto* pixel = pixels.data() + size_t(y) * frame.stride + size_t(x) * 4;
                            if (pixel[3] == 255 && std::abs(int(pixel[0]) - int(colors.foreground >> 24)) < 3 &&
                                std::abs(int(pixel[1]) - int((colors.foreground >> 16) & 255)) < 3 &&
                                std::abs(int(pixel[2]) - int((colors.foreground >> 8) & 255)) < 3) {
                                left = std::min(left, x);
                                right = std::max(right, x);
                                contained &= x / dpi >= safe.x + layout.time.x - 1 &&
                                             x / dpi <= safe.x + layout.time.x + layout.time.width + 1;
                            }
                        }
                    }
                    check(contained && right >= left && std::abs((left + right + 1) / (2 * dpi) - w / 2.) < 1.5,
                          "Time ink, including 180:00, must fit and remain centered");
                    const auto previous = pixels;
                    check(renderer.render(spec, settings, data, frame, safe) && pixels == previous,
                          "Unchanged timer frame remains deterministic");
                    ++renders;
                }
            }
        }
        Native instance(spec);
        CdLayout nativeLayout{};
        nativeLayout.struct_size = sizeof(nativeLayout);
        nativeLayout.logical_width = w;
        nativeLayout.logical_height = h;
        nativeLayout.safe_content = safe;
        nativeLayout.device_pixel_ratio = 1;
        instance.api.layout_changed(instance.api.instance, &nativeLayout);
        const auto click = [&](cybercanvas::Rect area) {
            instance.click(safe.x + area.x + area.width / 2, safe.y + area.y + area.height / 2);
        };
        const int redraws = instance.host.redraws;
        const auto idleTimers = instance.host.timers;
        for (const auto& [token, callback] : idleTimers) {
            callback.first(callback.second, GetTickCount64());
        }
        check(instance.host.redraws == redraws, "Stopped timer does not repaint on idle ticks");
        click(layout.start);
        check(nlohmann::json::parse(instance.save())["running"], "Visible primary button starts timer");
        click(layout.start);
        check(!nlohmann::json::parse(instance.save())["running"].get<bool>(), "Visible primary button pauses timer");
        click(layout.reset);
        const auto state = nlohmann::json::parse(instance.save());
        check(!state["running"].get<bool>() && state["remaining"] == 1500, "Visible reset button resets timer");
        const auto saved = instance.save();
        instance.click(2, 2);
        check(instance.save() == saved, "Tile margin does not activate controls");
        instance.api.set_paused(instance.api.instance, 1);
        click(layout.start);
        check(instance.save() == saved && instance.host.timers.empty(),
              "Hidden timer releases subscriptions and ignores input");
    }
    std::cout << renders << " timer renders: fixed grids, DPI, three palettes, state/readout/margin checks passed\n";
}

void countdownVisualChecks() {
    Renderer renderer;
    int renders = 0;
    for (int columns : {2, 4}) {
        const Spec spec{columns == 4 ? "com.cyberdesktop.countdown.1x4" : "com.cyberdesktop.countdown.1x2",
                        Kind::Countdown, 1, columns};
        for (int cell : {72, 80, 88}) {
            const int w = columns * cell, h = cell * 5 / 4;
            const CdRect safe{6, 6, double(w - 12), double(h - 12)};
            const auto layout = modernCountdownLayout(columns == 4, safe.width, safe.height);
            check(layout.readout.x >= 0 && layout.readout.x + layout.readout.width <= safe.width &&
                      layout.readout.y + layout.readout.height <= safe.height,
                  "Countdown readout inside panel");
            check(columns == 4 ? layout.title.y + layout.title.height < layout.date.y
                               : layout.title.y + layout.title.height < layout.readout.y,
                  "Countdown title does not overlap date or day group");
            for (double dpi : {1., 1.5, 2.}) {
                std::vector<uint8_t> pixels(size_t(w * dpi) * size_t(h * dpi) * 4);
                CdFrame frame{sizeof(frame),
                              uint32_t(w * dpi),
                              uint32_t(h * dpi),
                              uint32_t(w * dpi) * 4,
                              pixels.size(),
                              pixels.data(),
                              dpi};
                for (int mode : {0, 1, 2}) {
                    const auto colors =
                        mode == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(mode == 1);
                    auto settings = defaults(Kind::Countdown);
                    settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                                     {"background_fill",
                                      CD_SETTING_CHOICE,
                                      0,
                                      0,
                                      colors.gradient ? "linear" : "solid",
                                      0,
                                      0,
                                      {"solid", "linear"}},
                                     {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd},
                                     {"foreground", CD_SETTING_COLOR, colors.foreground},
                                     {"secondary", CD_SETTING_COLOR, colors.secondary},
                                     {"accent", CD_SETTING_COLOR, colors.accent}});
                    const int64_t cases[]{51, 0, -51, 9999, 3652058, -3652058};
                    for (int state = 0; state < 6; ++state) {
                        Data data;
                        data.days = cases[state];
                        if (state == 4) {
                            const CdSettingValue title{sizeof(title),
                                                       CD_SETTING_TEXT,
                                                       "title",
                                                       0,
                                                       0,
                                                       "这是一个很长的纪念日标题，需要保持在分配给标题的区域内"};
                            check(settings.apply(&title, 1) == CD_OK, "Long countdown title");
                        } else if (state == 5) {
                            const CdSettingValue options[]{
                                {sizeof(CdSettingValue), CD_SETTING_CHOICE, "language", 0, 0, "en"},
                                {sizeof(CdSettingValue), CD_SETTING_TEXT, "title", 0, 0,
                                 "A long anniversary event title"},
                                {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_background", 0}};
                            check(settings.apply(options, 3) == CD_OK, "Transparent English countdown");
                        }
                        check(renderer.render(spec, settings, data, frame, safe), "Countdown grid/DPI/theme render");
                        bool margins = true, premultiplied = true;
                        for (uint32_t y = 0; y < frame.height; ++y) {
                            for (uint32_t x = 0; x < frame.width; ++x) {
                                const auto* pixel = pixels.data() + size_t(y) * frame.stride + x * 4;
                                premultiplied &= pixel[0] <= pixel[3] && pixel[1] <= pixel[3] && pixel[2] <= pixel[3];
                                if (x < 6 * dpi || y < 6 * dpi || x >= frame.width - 6 * dpi ||
                                    y >= frame.height - 6 * dpi) {
                                    margins &= pixel[3] <= 90 && pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0;
                                }
                            }
                        }
                        check(premultiplied && margins,
                              "Countdown preserves four six-pixel margins and premultiplied output");
                        if (state != 5) {
                            const auto alpha = [&](uint32_t x, uint32_t y) {
                                return pixels[size_t(y) * frame.stride + x * 4 + 3];
                            };
                            check(alpha(uint32_t(6 * dpi), frame.height / 2) > 200 &&
                                      alpha(frame.width - uint32_t(6 * dpi) - 1, frame.height / 2) > 200 &&
                                      alpha(frame.width / 2, uint32_t(6 * dpi)) > 200 &&
                                      alpha(frame.width / 2, frame.height - uint32_t(6 * dpi) - 1) > 200,
                                  "All countdown panel edges begin at six logical pixels");
                        }

                        struct Bounds {
                            int left, right, top, bottom;
                        };

                        Bounds number{int(frame.width), -1, int(frame.height), -1}, unit = number;
                        for (int y = int((safe.y + layout.readout.y - 1) * dpi);
                             y < int((safe.y + layout.readout.y + layout.readout.height + 1) * dpi); ++y) {
                            for (int x = int((safe.x + layout.readout.x - 1) * dpi);
                                 x < int((safe.x + layout.readout.x + layout.readout.width + 1) * dpi); ++x) {
                                const auto* pixel = pixels.data() + size_t(y) * frame.stride + size_t(x) * 4;
                                const auto record = [&](uint32_t color, Bounds& bounds) {
                                    if (pixel[3] == 255 && std::abs(int(pixel[0]) - int(color >> 24)) < 3 &&
                                        std::abs(int(pixel[1]) - int((color >> 16) & 255)) < 3 &&
                                        std::abs(int(pixel[2]) - int((color >> 8) & 255)) < 3) {
                                        bounds.left = std::min(bounds.left, x);
                                        bounds.right = std::max(bounds.right, x);
                                        bounds.top = std::min(bounds.top, y);
                                        bounds.bottom = std::max(bounds.bottom, y);
                                    }
                                };
                                record(colors.accent, number);
                                record(colors.secondary, unit);
                            }
                        }
                        const double center =
                            (std::min(number.left, unit.left) + std::max(number.right, unit.right) + 1) / (2 * dpi);
                        check(number.right >= number.left && unit.right >= unit.left &&
                                  std::abs(center - safe.x - layout.readout.x - layout.readout.width / 2) < 1.5,
                              "Countdown number and unit ink stay centered as a group");
                        check(unit.left > number.right + 4 * layout.scale * dpi ||
                                  unit.top > number.bottom + 3 * layout.scale * dpi,
                              "Countdown unit cannot overlap large day numbers");
                        const auto before = pixels;
                        check(renderer.render(spec, settings, data, frame, safe) && before == pixels,
                              "Unchanged countdown frame is deterministic");
                        ++renders;
                    }
                }
            }
        }
        Native instance(spec);
        instance.layout(columns * 80, 100);
        const auto redraws = instance.host.redraws;
        const auto timers = instance.host.timers;
        for (const auto& [token, callback] : timers) {
            callback.first(callback.second, GetTickCount64());
        }
        check(instance.host.redraws == redraws, "Unchanged countdown does not repaint on idle ticks");
        const auto saved = instance.save();
        instance.click(10, 10);
        check(instance.save() == saved, "Countdown calendar icon does not add a new action");
        instance.api.set_paused(instance.api.instance, 1);
        check(instance.host.timers.empty(), "Hidden countdown releases its timer");
    }
    std::cout << renders
              << " countdown renders: real grids, DPI, palettes, margins, large and past day groups passed\n";
}

struct ClipboardTest {
    HDESK desktop;
    bool passed = false;
};

DWORD WINAPI isolatedClipboard(void* pointer) {
    auto& test = *static_cast<ClipboardTest*>(pointer);
    try {
        check(SetThreadDesktop(test.desktop) != FALSE, "private test desktop");
        Native notes({"notes", Kind::Notes, 1, 4});
        notes.layout(308, 99);
        notes.click(45, 42);
        const auto read = []() {
            std::wstring text;
            check(OpenClipboard(nullptr) != FALSE, "open private clipboard");
            auto memory = GetClipboardData(CF_UNICODETEXT);
            if (memory) {
                const auto* bytes = static_cast<const wchar_t*>(GlobalLock(memory));
                if (bytes) {
                    text = bytes;
                    GlobalUnlock(memory);
                }
            }
            CloseClipboard();
            return text;
        };
        check(read() == wide(defaults(Kind::Notes).at("text").text), "copy entire note to private clipboard");
        CdSettingValue mode{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "copy_all", 0};
        check(notes.api.apply_settings(notes.api.instance, &mode, 1) == CD_OK, "copy single-line mode");
        notes.click(45, 63);
        check(read() == L"今天也要把事情做好", "copy selected line to private clipboard");
        test.passed = true;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
    }
    return 0;
}

bool clipboardTest() {
    // A separate window station owns a separate clipboard. Never overwrite the
    // user's clipboard just to verify the note widget's copy action.
    const auto original = GetProcessWindowStation();
    auto station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    if (!station)
        return false;
    if (!SetProcessWindowStation(station)) {
        CloseWindowStation(station);
        return false;
    }
    auto desktop = CreateDesktopW(L"Default", nullptr, nullptr, 0,
                                  DESKTOP_CREATEWINDOW | DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS, nullptr);
    ClipboardTest state{desktop};
    HANDLE thread = desktop ? CreateThread(nullptr, 0, isolatedClipboard, &state, 0, nullptr) : nullptr;
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    SetProcessWindowStation(original);
    if (desktop)
        CloseDesktop(desktop);
    CloseWindowStation(station);
    return state.passed;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc > 1 && std::wstring(argv[1]) == L"--live-rss") {
            throw std::runtime_error("Live RSS checks now belong to the private host content service");
        }
        if (argc > 1 && std::wstring(argv[1]) == L"--clipboard-isolated") {
            check(clipboardTest(), "isolated clipboard integration");
            std::cout << "Isolated clipboard integration passed; user clipboard "
                         "unchanged\n";
            return 0;
        }
        check(driveRoot("C:\\") && driveRoot("d:/") && !driveRoot("\\\\server\\share") && !driveRoot("C:folder"),
              "drive root validation");
        check(webUrl("https://example.org/feed.xml") && !webUrl("file:///x") &&
                  !webUrl("https://user:pass@example.org/") && !webUrl("javascript:evil") &&
                  !webUrl("https://example.org/\r\nevil"),
              "URL validation");
        check(daysUntil("2027-01-01", false, 2026, 10, 13) == 80, "date difference");
        check(daysUntil("2024-02-29", true, 2026, 10, 13) == 504, "annual leap date");
        check(daysUntil("2026-10-12", false, 2026, 10, 13) == -1, "elapsed day");
        check(daysUntil("2026-10-13", true, 2026, 10, 13) == 0, "anniversary today");
        bool invalid = false;
        try {
            daysUntil("2026-02-30", false, 2026, 1, 1);
        } catch (...) {
            invalid = true;
        }
        check(invalid, "invalid calendar date");
        timerVisualChecks();
        countdownVisualChecks();
        Data tasks;
        reconcileTasks(tasks, "A\nA\nB");
        tasks.tasks[1].done = true;
        reconcileTasks(tasks, "B\nA\nA\nC");
        check(tasks.tasks.size() == 4 && !tasks.tasks[1].done && tasks.tasks[2].done, "duplicate task reconciliation");
        const auto encoded = stateBytes(tasks, Kind::Todo);
        Data restored;
        check(restoreBytes(restored, Kind::Todo, encoded) && restored.tasks == tasks.tasks, "task persistence");
        const auto prior = restored.tasks;
        check(!restoreBytes(restored, Kind::Todo, "{bad") && prior == restored.tasks, "invalid state atomic");
        Data clock;
        clock.running = true;
        clock.deadline = 1000;
        auto settings = defaults(Kind::Timer);
        advanceTimer(clock, settings, 900);
        check(clock.remaining == 100 && clock.running, "deadline advance");
        advanceTimer(clock, settings, 1001);
        check(clock.finished && !clock.running && clock.completed == 1, "timer completion");
        advanceTimer(clock, settings, 2000);
        check(clock.completed == 1, "completion not repeated");
        CdSettingValue automatic{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "auto_break", 1};
        settings.apply(&automatic, 1);
        clock = {};
        clock.running = true;
        clock.deadline = 1;
        advanceTimer(clock, settings, 2);
        check(clock.resting && clock.running && clock.remaining == 300, "automatic break");
        advanceTimer(clock, settings, 302);
        check(clock.finished && !clock.running, "break completion");
        for (int width : {154, 186, 218, 250, 314}) {
            const Spec spec{"object-timer", Kind::Timer, 2, 2, true};
            Native n(spec);
            const int height = (width + 6) * 5 / 4 - 6;
            n.layout(width, height);
            const auto hits = hitRegions(spec, {}, defaults(Kind::Timer, true), {0, 0, double(width), double(height)});
            check(hits.size() == 2 && hits[0].rect.width >= 16 && hits[1].rect.width >= 16,
                  "freestanding stopwatch keeps two accessible button targets at every fixed preset");
            n.click(hits[0].rect.x + hits[0].rect.width / 2, hits[0].rect.y + hits[0].rect.height / 2);
            check(nlohmann::json::parse(n.save())["running"], "stopwatch physical play button starts the deadline");
            n.click(hits[1].rect.x + hits[1].rect.width / 2, hits[1].rect.y + hits[1].rect.height / 2);
            const auto state = nlohmann::json::parse(n.save());
            check(!state["running"].get<bool>() && state["remaining"] == 1500,
                  "stopwatch physical reset button restores the configured focus duration");
            const auto before = n.save();
            n.click(0, 0);
            check(n.save() == before, "transparent stopwatch margins do not activate controls");
        }
        {
            Native n({"timer", Kind::Timer, 1, 2, true});
            n.layout(154, 99);
            n.click(45, 76);
            auto state = nlohmann::json::parse(n.save());
            check(state["running"] == true, "timer start click");
            n.click(45, 76);
            state = nlohmann::json::parse(n.save());
            check(state["running"] == false, "timer pause click");
            n.click(45, 76);
            const auto saved = n.save();
            n.api.set_paused(n.api.instance, 1);
            n.click(45, 76);
            check(n.save() == saved && n.host.timers.empty(), "paused input and subscriptions");
            Native other({"timer", Kind::Timer, 1, 2});
            check(other.api.restore_state(other.api.instance, reinterpret_cast<const uint8_t*>(saved.data()),
                                          saved.size()) == CD_OK,
                  "timer restore");
            check(nlohmann::json::parse(other.save())["running"] == true, "timer running survives restore");
        }
        {
            Native n({"todo", Kind::Todo, 2, 4});
            n.layout(308, 198);
            n.click(50, 50);
            check(nlohmann::json::parse(n.save())["tasks"][0]["done"] == true, "task check");
            const auto saved = n.save();
            Native other({"todo", Kind::Todo, 2, 4});
            check(other.api.restore_state(other.api.instance, reinterpret_cast<const uint8_t*>(saved.data()),
                                          saved.size()) == CD_OK &&
                      other.save() == saved,
                  "task native roundtrip");
            check(other.api.restore_state(other.api.instance, nullptr, 0) == CD_OK &&
                      !nlohmann::json::parse(other.save())["tasks"][0]["done"].get<bool>(),
                  "empty state resets task completion");
            CdInput event{sizeof(event), CD_INPUT_PRESS, CD_BUTTON_LEFT, 0, 50, 50, 0};
            n.api.input(n.api.instance, &event);
            event.kind = CD_INPUT_MOVE;
            event.x = 70;
            n.api.input(n.api.instance, &event);
            event.kind = CD_INPUT_RELEASE;
            event.x = 50;
            n.api.input(n.api.instance, &event);
            check(n.save() == saved, "drag is not a click");
            CdSettingValue changes[2]{{sizeof(CdSettingValue), CD_SETTING_TEXT, "tasks", 0, 0, "Changed"},
                                      {sizeof(CdSettingValue), CD_SETTING_CHOICE, "language", 0, 0, "de"}};
            check(n.api.apply_settings(n.api.instance, changes, 2) == CD_ERROR_ARGUMENT && n.save() == saved,
                  "atomic settings");
        }
        {
            Native n({"date", Kind::Countdown, 1, 2});
            CdSettingValue date{sizeof(CdSettingValue), CD_SETTING_TEXT, "date", 0, 0, "2026-02-30"};
            check(n.api.apply_settings(n.api.instance, &date, 1) == CD_ERROR_ARGUMENT, "invalid date setting");
        }
        {
            Native n({"network", Kind::Network, 1, 4, true});
            const CdSettingValue appearance{sizeof(appearance), CD_SETTING_CHOICE, "appearance", 0, 0, "mechanical"};
            check(n.api.apply_settings(n.api.instance, &appearance, 1) == CD_ERROR_ARGUMENT,
                  "mechanical plugin has fixed appearance");
            CdSystemInfo metrics{sizeof(metrics), 0, 0, 0, 0, 512, 4096};
            check(n.host.system != nullptr, "network subscribes host sampler");
            n.host.system(n.host.systemUser, &metrics);
            metrics.network_down_bytes_per_second *= 4;
            n.host.system(n.host.systemUser, &metrics);
            BOOL animations = TRUE;
            SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
            check(n.host.timers.size() == (animations ? 1u : 0u), "network schedules only a changed-needle transition");
            if (animations) {
                Sleep(620);
                const auto callbacks = n.host.timers;
                for (const auto& [token, callback] : callbacks) {
                    if (n.host.timers.contains(token)) {
                        callback.first(callback.second, GetTickCount64());
                    }
                }
                check(n.host.timers.empty() && n.host.system,
                      "network settles while preserving its sampler subscription");
            }
            const CdSettingValue reduced{sizeof(reduced), CD_SETTING_TOGGLE, "reduced_motion", 1};
            check(n.api.apply_settings(n.api.instance, &reduced, 1) == CD_OK, "network reduced motion setting");
            metrics.network_down_bytes_per_second *= 2;
            n.host.system(n.host.systemUser, &metrics);
            check(n.host.timers.empty(), "reduced network motion never schedules decorative frames");
            const auto redraws = n.host.redraws;
            n.api.set_paused(n.api.instance, 1);
            check(n.host.system == nullptr, "network pause unsubscribes");
            check(n.host.redraws == redraws, "pause does not redraw");
        }
        Renderer renderer;
        for (int kind = 0; kind < 7; ++kind)
            for (const auto dimensions :
                 std::vector<std::pair<int, int>>{{154, 99}, {308, 99}, {154, 198}, {308, 198}, {130, 258}}) {
                const auto [w, h] = dimensions;
                auto s = defaults(Kind(kind));
                Data d;
                d.valid = true;
                d.total = 100;
                d.free = 40;
                d.available = 40;
                d.articles = {{"First", "https://example.org/first", "Tue, 13 Oct 2026 12:00:00 GMT"},
                              {"Second", "https://example.org/second", ""}};
                reconcileTasks(d, "First\nSecond\nThird");
                std::vector<uint8_t> rgba(size_t(w) * h * 4);
                CdFrame f{sizeof(f), uint32_t(w), uint32_t(h), uint32_t(w * 4), rgba.size(), rgba.data(), 1};
                check(renderer.render({"render", Kind(kind), h > 150 ? 2 : 1, w > 200 ? 4 : 2}, s, d, f, {}),
                      "render different aspect ratios");
                check(std::any_of(rgba.begin(), rgba.end(),
                                  [](uint8_t b) {
                                      return b != 0;
                                  }),
                      "visible pixels");
                bool premultiplied = true;
                for (size_t p = 0; p < rgba.size(); p += 4)
                    premultiplied &= rgba[p] <= rgba[p + 3] && rgba[p + 1] <= rgba[p + 3] && rgba[p + 2] <= rgba[p + 3];
                check(premultiplied, "premultiplied RGBA");
            }
        std::cout << checks << " focused productivity checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << " after " << checks << " checks\n";
        return 1;
    }
}
