#include <sdk/Appearance.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/widget-suite/ModernCalendar.h"
#include "plugins/widget-suite/Widget.h"
#include "tools/Runtime.h"

namespace {
using namespace widgetplugin;

void check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

cdsdk::Settings palette(int theme) {
    auto settings = defaults(Kind::Calendar);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.calendar.2x4")
                                   : cdsdk::widgetThemePalette(theme == 1);
    const CdSettingValue values[]{{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
    check(settings.apply(values, uint32_t(std::size(values))) == CD_OK, "Calendar palette accepted");
    return settings;
}

void monthCells() {
    const auto monday = modernCalendarCells({2026, 11, 12}, 0, true, false);
    check(!monday[0].visible && monday[6].day == 1 && monday[17].today && monday[17].weekday == 4,
          "Monday-first November and today's Thursday position");
    check(std::count_if(monday.begin(), monday.end(),
                        [](auto cell) {
                            return cell.visible;
                        }) == 30,
          "November contains exactly thirty visible dates");
    const auto sunday = modernCalendarCells({2026, 11, 12}, 0, false, false);
    check(sunday[0].day == 1 && sunday[0].current && sunday[11].today, "Sunday-first position");
    const auto adjacent = modernCalendarCells({2026, 11, 12}, 0, true, true);
    check(adjacent[0].visible && !adjacent[0].current && adjacent[0].day == 26 && adjacent.back().day == 6,
          "Adjacent October and December dates");
    const auto leap = modernCalendarCells({2024, 2, 29}, 0, true, false);
    check(std::count_if(leap.begin(), leap.end(),
                        [](auto cell) {
                            return cell.visible;
                        }) == 29 &&
              leap[31].today,
          "Leap day remains selectable as today");
    const auto previous = modernCalendarCells({2026, 1, 12}, -1, true, false);
    check(std::count_if(previous.begin(), previous.end(),
                        [](auto cell) {
                            return cell.current;
                        }) == 31 &&
              std::none_of(previous.begin(), previous.end(),
                           [](auto cell) {
                               return cell.today;
                           }),
          "Previous December crosses the year without a false today highlight");
}

double benchmark() {
    Canvas canvas;
    const Spec spec{"com.cyberdesktop.calendar.2x4", Kind::Calendar, 2, 4};
    auto settings = palette(0);
    constexpr uint32_t width = 640, height = 400;
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), 2};
    const auto render = [&] {
        check(canvas.render(spec, settings, {}, {}, {}, 1, {2026, 11, 12}, 0, frame, {6, 6, 308, 188}),
              "Calendar benchmark rendered");
    };
    for (int index = 0; index < 5; ++index) {
        render();
    }
    const auto start = std::chrono::steady_clock::now();
    constexpr int count = 120;
    for (int index = 0; index < count; ++index) {
        render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / count;
}

nlohmann::json verify(const std::filesystem::path& output) {
    monthCells();
    nlohmann::json cases = nlohmann::json::array();
    const Spec spec{"com.cyberdesktop.calendar.2x4", Kind::Calendar, 2, 4};
    for (int theme = 0; theme < 3; ++theme) {
        for (int cell : {72, 80, 88}) {
            for (bool square : {false, true}) {
                for (double dpi : {1., 1.25, 1.5, 2.}) {
                    cdsdk::MockHost host;
                    host.backgroundServicesEnabled = false;
                    Canvas canvas;
                    const CdCreateContext context{sizeof(context), 1, spec.id, "calendar-design", "", &host.api, &host};
                    int action = 0;
                    canvas.bind(context, [&](uint32_t id) {
                        action = int(id);
                    });
                    auto settings = palette(theme);
                    const int logicalWidth = 4 * cell, logicalHeight = square ? 2 * cell : cell * 5 / 2;
                    const uint32_t width = uint32_t(std::ceil(logicalWidth * dpi)),
                                   height = uint32_t(std::ceil(logicalHeight * dpi));
                    std::vector<uint8_t> pixels(size_t(width) * height * 4);
                    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                    const CdRect safe{6, 6, double(logicalWidth - 12), double(logicalHeight - 12)};
                    const auto layout = arrangeModernCalendar(safe.width, safe.height);
                    check(layout.dateSize <= layout.dates.height / 6 &&
                              layout.buttons[1].x + layout.buttons[1].width <= safe.width,
                          "Calendar rows and header buttons fit the real footprint");
                    const auto render = [&](int offset = 0) {
                        check(canvas.render(spec, settings, {}, {}, {}, 1, {2026, 11, 12}, offset, frame, safe),
                              "Calendar real-DPI render");
                    };
                    render();
                    const auto original = pixels;
                    for (uint32_t y = 0; y < height; ++y) {
                        for (uint32_t x = 0; x < width; ++x) {
                            if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (logicalWidth - 6) * dpi ||
                                y + .5 > (logicalHeight - 6) * dpi) {
                                check(pixels[(size_t(y) * width + x) * 4 + 3] < 150,
                                      "All four sides retain six logical pixels");
                            }
                        }
                    }
                    if (cell == 80 && dpi == 2 && !square) {
                        const auto name = theme == 0   ? L"preview-light.png"
                                          : theme == 1 ? L"preview-dark.png"
                                                       : L"preview-color.png";
                        check(canvas.savePng((output / name).wstring(), frame), "Native calendar thumbnail saved");
                        if (theme == 0) {
                            check(canvas.savePng((output / L"preview.png").wstring(), frame),
                                  "Default calendar thumbnail saved");
                        }
                    }
                    render(1);
                    check(pixels != original, "Month navigation updates the calendar");
                    render();
                    check(pixels == original, "Returning to this month restores the exact original view");
                    for (size_t index = 0; index < layout.buttons.size(); ++index) {
                        action = 0;
                        const auto button = layout.buttons[index];
                        CdInput input{};
                        input.struct_size = sizeof(input);
                        input.x = safe.x + button.x + button.width / 2;
                        input.y = safe.y + button.y + button.height / 2;
                        input.kind = CD_INPUT_PRESS;
                        input.buttons = CD_BUTTON_LEFT;
                        canvas.input(input);
                        input.kind = CD_INPUT_RELEASE;
                        input.buttons = 0;
                        canvas.input(input);
                        check(action == int(index + 1), "Month controls use their exact painted hit rectangles");
                    }
                    canvas.cancelInput();
                    const CdSettingValue preferences[]{
                        {sizeof(CdSettingValue), CD_SETTING_CHOICE, "week_start", 0, 0, "sunday"},
                        {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "adjacent_days", 1},
                        {sizeof(CdSettingValue), CD_SETTING_CHOICE, "language", 0, 0, "en"}};
                    check(settings.apply(preferences, 3) == CD_OK, "Existing calendar preferences accepted");
                    render();
                    check(pixels != original, "English, Sunday-first and adjacent dates remain functional");
                    if (theme == 0 && cell == 80 && dpi == 2 && !square) {
                        check(canvas.savePng((output / L"english-sunday.png").wstring(), frame),
                              "English example saved");
                    }
                    check(std::none_of(host.subscriptions.begin(), host.subscriptions.end(),
                                       [](const auto& entry) {
                                           return entry.second.timer && entry.second.interval != 3.;
                                       }),
                          "Calendar view adds no polling or animation timers");
                    cases.push_back({{"theme", theme},
                                     {"cell", cell},
                                     {"square", square},
                                     {"dpi", dpi},
                                     {"dateSize", layout.dateSize},
                                     {"frameBytes", pixels.size()}});
                }
            }
        }
    }
    return cases;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 2 || argc == 3, "Output directory and optional baseline mode required");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    const bool baseline = argc == 3 && std::wstring_view(argv[2]) == L"baseline";
    const auto cases = baseline ? nlohmann::json::array() : verify(output);
    const auto elapsed = benchmark();
    const nlohmann::json report{{"passed", true},
                                {"cases", cases},
                                {"samples", 120},
                                {"renderAndReadbackWallMs", elapsed},
                                {"gpuMeasured", false}};
    std::ofstream(output / (baseline ? "baseline.json" : "report.json")) << report.dump(2);
    std::cout << "PASS: " << cases.size() << " calendar layouts; render + readback wall " << elapsed << " ms/frame\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
