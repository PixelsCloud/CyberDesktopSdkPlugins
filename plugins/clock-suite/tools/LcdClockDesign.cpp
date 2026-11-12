#include <sdk/Appearance.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/clock-suite/Clock.h"
#include "plugins/clock-suite/LcdClock.h"
#include "tools/Runtime.h"

namespace {
using namespace clockplugin;

void check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

CdColor color(uint32_t value) {
    return {uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)};
}

Options appearance(Spec spec, int theme) {
    auto result = options(defaults(spec), {});
    result.appearance = theme == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(theme == 1);
    result.primary = color(result.appearance.foreground);
    result.secondary = color(result.appearance.secondary);
    result.accent = color(result.appearance.accent);
    result.appearance.radius = 12;
    return result;
}

double benchmark() {
    Renderer renderer;
    const Spec spec{"com.cyberdesktop.clock.lcd.1x4", false, 1, 4, false, Display::Lcd};
    const auto style = appearance(spec, 0);
    constexpr uint32_t width = 640, height = 200;
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), 2};
    const Time time{2026, 11, 12, 4, 0, 56, 39, 0};
    const auto render = [&] {
        check(renderer.render(spec, style, time, frame, {6, 6, 308, 88}), "LCD benchmark render");
    };
    for (int index = 0; index < 5; ++index) {
        render();
    }
    const auto begin = std::chrono::steady_clock::now();
    for (int index = 0; index < 120; ++index) {
        render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() / 120;
}

int verify(const std::filesystem::path& output) {
    int cases = 0;
    cdsdk::MockHost host;
    host.backgroundServicesEnabled = false;
    Renderer renderer;
    const CdCreateContext context{sizeof(context), 1,    "com.cyberdesktop.clock.lcd.1x2", "lcd-design", "",
                                  &host.api,       &host};
    renderer.bindOutput(context);
    for (const int columns : {2, 4}) {
        const char* id = columns == 2 ? "com.cyberdesktop.clock.lcd.1x2" : "com.cyberdesktop.clock.lcd.1x4";
        const auto folder = columns == 2 ? L"lcd-1x2" : L"lcd-1x4";
        std::filesystem::create_directories(output / folder);
        const Spec spec{id, false, 1, columns, false, Display::Lcd};
        for (const int theme : {0, 1, 2}) {
            for (const int cell : {72, 80, 88}) {
                for (const bool square : {false, true}) {
                    for (const double dpi : {1., 1.25, 1.5, 2.}) {
                        const int logicalWidth = cell * columns, logicalHeight = square ? cell : cell * 5 / 4;
                        const uint32_t width = uint32_t(std::ceil(logicalWidth * dpi)),
                                       height = uint32_t(std::ceil(logicalHeight * dpi));
                        std::vector<uint8_t> pixels(size_t(width) * height * 4);
                        const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                        const Rect safe{6, 6, double(logicalWidth - 12), double(logicalHeight - 12)};
                        auto style = appearance(spec, theme);
                        Time time{2026, 11, 12, 4, 0, 56, 39, 0};
                        std::string error;
                        const auto render = [&] {
                            check(renderer.render(spec, style, time, frame, safe, &error), error.c_str());
                        };
                        render();
                        const auto original = pixels;
                        for (uint32_t y = 0; y < height; ++y) {
                            for (uint32_t x = 0; x < width; ++x) {
                                if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (logicalWidth - 6) * dpi ||
                                    y + .5 > (logicalHeight - 6) * dpi) {
                                    check(pixels[(size_t(y) * width + x) * 4 + 3] < 160,
                                          "Every side retains six logical pixels");
                                }
                            }
                        }
                        const auto layout = arrangeLcdClock(spec, style, safe.width, safe.height);
                        if (columns == 4) {
                            check(layout.month.x < layout.time.x && layout.second.x > layout.time.x + layout.time.width,
                                  "Wide clock places date, time and seconds in separate horizontal columns");
                            check(layout.month.x < safe.width * .1 &&
                                      layout.second.x + layout.second.width > safe.width * .9,
                                  "Date and seconds use both ends of the wide footprint");
                        }
                        if (cell == 80 && dpi == 2 && !square) {
                            const auto file = theme == 0   ? L"preview-light.png"
                                              : theme == 1 ? L"preview-dark.png"
                                                           : L"preview-color.png";
                            check(renderer.savePng((output / folder / file).wstring(), frame, {}), "LCD preview saved");
                            if (theme == 0) {
                                check(renderer.savePng((output / folder / L"preview.png").wstring(), frame, {}),
                                      "Default LCD preview saved");
                            }
                        }
                        ++time.second;
                        render();
                        check(pixels != original, "Seconds update changes pixels");
                        --time.second;
                        render();
                        check(pixels == original, "Static clock repaint is deterministic after resource reuse");
                        style.twelveHour = true;
                        render();
                        check(pixels != original, "Midnight uses twelve-hour digits");
                        style.twelveHour = false;
                        style.seconds = false;
                        render();
                        check(pixels != original, "Seconds toggle changes the layout");
                        style.date = style.weekday = false;
                        render();
                        const auto plain = arrangeLcdClock(spec, style, safe.width, safe.height);
                        check(plain.time.width >= layout.time.width && plain.second.width == 0,
                              "Optional information releases its space to the main clock");
                        style = appearance(spec, theme);
                        style.language = "en";
                        style.dateFormat = "long";
                        render();
                        if (theme == 0 && cell == 80 && dpi == 2 && !square) {
                            check(renderer.savePng((output / folder / L"english.png").wstring(), frame, {}),
                                  "English LCD example saved");
                        }
                        ++cases;
                    }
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
    const int cases = baseline ? 0 : verify(output);
    const double elapsed = benchmark();
    std::ofstream report(output / (baseline ? "baseline.json" : "report.json"));
    report << "{\"passed\":true,\"cases\":" << cases << ",\"samples\":120,\"renderReadbackWallMs\":" << elapsed
           << ",\"gpuMeasured\":false}\n";
    std::cout << "PASS: " << cases << " LCD layouts; render + readback wall " << elapsed << " ms/frame\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
