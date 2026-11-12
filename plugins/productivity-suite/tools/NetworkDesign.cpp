#include <sdk/Appearance.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "plugins/productivity-suite/Productivity.h"
#include "tools/PreviewIcons.h"
#include "tools/Runtime.h"

namespace {
using namespace productivity;

void check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

cdsdk::Settings palette(int theme, const char* id) {
    auto settings = defaults(Kind::Network);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette(id) : cdsdk::widgetThemePalette(theme == 1);
    const CdSettingValue values[]{{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
    check(settings.apply(values, uint32_t(std::size(values))) == CD_OK, "Network palette accepted");
    return settings;
}

Data sample() {
    Data result;
    result.valid = true;
    result.down = uint64_t(42.8 * 1024);
    result.up = 461 * 1024;
    for (int i = 0; i < 60; ++i) {
        result.history.emplace_back(uint64_t((.2 + .65 * std::pow(std::sin(i * .63), 8)) * 80000),
                                    uint64_t((.1 + .22 * std::pow(std::sin(i * .41), 6)) * 1500000));
    }
    return result;
}

double benchmark(int columns, double dpi) {
    cdsdk::MockHost host;
    host.backgroundServicesEnabled = false;
    Renderer renderer;
    const char* id = columns == 4 ? "com.cyberdesktop.network.1x4" : "com.cyberdesktop.network.1x2";
    const Spec spec{id, Kind::Network, 1, columns};
    const CdCreateContext context{sizeof(context), 1, id, "network-benchmark", "", &host.api, &host};
    renderer.bind(context, [](uint32_t) {
    });
    const auto settings = palette(0, id);
    auto data = sample();
    const auto width = uint32_t(columns * 80 * dpi), height = uint32_t(100 * dpi);
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
    const auto render = [&] {
        check(renderer.render(spec, settings, data, frame, {6, 6, double(columns * 80 - 12), 88}),
              "Network benchmark render");
    };
    for (int i = 0; i < 5; ++i) {
        render();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 120; ++i) {
        if (i % 4 == 0) {
            data.history.pop_front();
            data.history.emplace_back(++data.down, ++data.up);
        }
        render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 120;
}

int verify(const std::filesystem::path& output) {
    cdsdk::PreviewIcons icons;
    for (const char* name : {"arrow-down", "arrow-up"}) {
        std::vector<uint8_t> pixels(16 * 16 * 4);
        const CdFrame frame{sizeof(frame), 16, 16, 64, pixels.size(), pixels.data(), 1};
        check(icons.raster(name, 0xFFFFFFFF, &frame) == CD_OK && std::any_of(pixels.begin(), pixels.end(),
                                                                             [](uint8_t value) {
                                                                                 return value != 0;
                                                                             }),
              "Both original Lucide direction icons are present in native previews");
    }
    int cases = 0;
    cdsdk::MockHost host;
    host.backgroundServicesEnabled = false;
    Renderer renderer;
    const CdCreateContext context{sizeof(context), 1,    "com.cyberdesktop.network.1x2", "network-design", "",
                                  &host.api,       &host};
    renderer.bind(context, [](uint32_t) {
    });
    for (const int columns : {2, 4}) {
        const char* id = columns == 4 ? "com.cyberdesktop.network.1x4" : "com.cyberdesktop.network.1x2";
        const auto folder = columns == 4 ? L"network-1x4" : L"network-1x2";
        std::filesystem::create_directories(output / folder);
        const Spec spec{id, Kind::Network, 1, columns};
        for (const int theme : {0, 1, 2}) {
            for (const int cell : {72, 80, 88}) {
                for (const bool square : {false, true}) {
                    for (const double dpi : {1., 1.25, 1.5, 2.}) {
                        const int logicalWidth = cell * columns, logicalHeight = square ? cell : cell * 5 / 4;
                        const auto width = uint32_t(std::ceil(logicalWidth * dpi));
                        const auto height = uint32_t(std::ceil(logicalHeight * dpi));
                        std::vector<uint8_t> pixels(size_t(width) * height * 4);
                        const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                        const CdRect safe{6, 6, double(logicalWidth - 12), double(logicalHeight - 12)};
                        auto settings = palette(theme, id);
                        auto data = sample();
                        const auto render = [&] {
                            check(renderer.render(spec, settings, data, frame, safe), "Network native layout render");
                        };
                        render();
                        const auto original = pixels;
                        for (uint32_t y = 0; y < height; ++y) {
                            for (uint32_t x = 0; x < width; ++x) {
                                if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (logicalWidth - 6) * dpi ||
                                    y + .5 > (logicalHeight - 6) * dpi) {
                                    check(pixels[(size_t(y) * width + x) * 4 + 3] < 160,
                                          "Network body retains six logical pixels on every side");
                                }
                            }
                        }
                        const bool screenshot = cell == 80 && dpi == 2 && !square;
                        if (screenshot) {
                            const auto file = theme == 0   ? L"preview-light.png"
                                              : theme == 1 ? L"preview-dark.png"
                                                           : L"preview-color.png";
                            check(renderer.savePng(output / folder / file, frame), "Native network preview saved");
                            if (theme == 0) {
                                check(renderer.savePng(output / folder / L"preview.png", frame),
                                      "Default preview saved");
                            }
                        }
                        const CdSettingValue history{sizeof(history), CD_SETTING_TOGGLE, "history", 0};
                        check(settings.apply(&history, 1) == CD_OK, "History setting accepted");
                        render();
                        check(pixels != original, "Both sizes independently hide their history charts");
                        settings = palette(theme, id);
                        data.valid = false;
                        render();
                        check(pixels != original, "Unavailable service data renders placeholders");
                        data = sample();
                        data.down = 0;
                        data.up = std::numeric_limits<uint64_t>::max();
                        render();
                        if (screenshot && theme == 0) {
                            check(renderer.savePng(output / folder / L"extreme-rates.png", frame),
                                  "Extreme rate preview");
                        }
                        const CdSettingValue english{sizeof(english), CD_SETTING_CHOICE, "language", 0, 0, "en"};
                        check(settings.apply(&english, 1) == CD_OK, "Existing language setting accepted");
                        render();
                        if (screenshot && theme == 0) {
                            check(renderer.savePng(output / folder / L"english.png", frame), "English preview");
                        }
                        ++cases;
                    }
                }
            }
        }
    }
    check(std::none_of(host.subscriptions.begin(), host.subscriptions.end(),
                       [](const auto& entry) {
                           return entry.second.timer && entry.second.interval != 3.;
                       }),
          "Network rendering adds no sampling or animation timer");
    return cases;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 2 || argc == 3, "Output directory and optional baseline mode required");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    const bool baseline = argc == 3 && std::wstring_view(argv[2]) == L"baseline";
    const int cases = baseline ? 0 : verify(output);
    nlohmann::json timings = nlohmann::json::array();
    for (int columns : {2, 4}) {
        for (double dpi : {1., 2.}) {
            timings.push_back({{"columns", columns}, {"dpi", dpi}, {"renderReadbackWallMs", benchmark(columns, dpi)}});
        }
    }
    std::ofstream(output / (baseline ? "baseline.json" : "report.json")) << nlohmann::json{
        {"passed", true},
        {"cases", cases},
        {"samples", 120},
        {"gpuMeasured", false},
        {"timings", timings}}.dump(2);
    std::cout << "PASS: " << cases << " network layouts; " << timings.dump() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
