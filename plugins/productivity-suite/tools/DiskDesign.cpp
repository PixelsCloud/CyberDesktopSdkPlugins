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
#include <string>
#include <string_view>
#include <vector>

#include "plugins/productivity-suite/CapacityText.h"
#include "plugins/productivity-suite/ModernDisk.h"
#include "plugins/productivity-suite/Productivity.h"
#include "tools/Runtime.h"

namespace {
using namespace productivity;

void check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

cdsdk::Settings palette(int theme, const char* id) {
    auto settings = defaults(Kind::Disk);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette(id) : cdsdk::widgetThemePalette(theme == 1);
    const CdSettingValue values[]{{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
    check(settings.apply(values, uint32_t(std::size(values))) == CD_OK, "Disk palette accepted");
    return settings;
}

Data sample() {
    Data data;
    data.valid = true;
    data.total = 931ull << 30;
    data.free = uint64_t(50.9 * (1ull << 30));
    return data;
}

void readings() {
    auto data = sample();
    check(diskReading(data).valid && diskReading(data).warning && std::lround(diskReading(data).fraction * 100) == 95,
          "Example shows 95 percent used, rather than free percent");
    check(capacityText(data.free) == L"50.9 GB" && capacityText(data.total) == L"931 GB" &&
              capacityText(1024, true) == L"1.00 KB/s",
          "Shared capacity formatter preserves bytes and rate units");
    data.free = data.total;
    check(diskReading(data).fraction == 0 && !diskReading(data).warning, "An empty disk has zero used space");
    data.free = 0;
    check(diskReading(data).fraction == 1 && diskReading(data).warning, "A full disk shows one hundred percent");
    data.total = std::numeric_limits<uint64_t>::max();
    check(diskReading(data).fraction == 1, "Largest byte count cannot overflow the percentage");
    data.total = 1000;
    data.free = 100;
    check(diskReading(data).warning, "Warning starts at ninety percent");
    data.free = 101;
    check(!diskReading(data).warning, "A reading below ninety percent keeps the normal bar color");
    data.free = 1001;
    check(!diskReading(data).valid, "Malformed free-byte count cannot underflow unsigned subtraction");
    data.total = data.free = 0;
    check(!diskReading(data).valid, "Zero total capacity is unavailable rather than an empty disk");
    data = sample();
    data.valid = false;
    check(!diskReading(data).valid, "Unavailable service data is never shown as zero percent");
}

double benchmark(bool large) {
    cdsdk::MockHost host;
    host.backgroundServicesEnabled = false;
    Renderer renderer;
    const char* id = large ? "com.cyberdesktop.disk.2x2" : "com.cyberdesktop.disk.1x2";
    const Spec spec{id, Kind::Disk, large ? 2 : 1, 2};
    const CdCreateContext context{sizeof(context), 1, id, "disk-benchmark", "", &host.api, &host};
    renderer.bind(context, [](uint32_t) {
    });
    const auto settings = palette(0, id);
    const auto data = sample();
    const uint32_t width = 320, height = large ? 400 : 200;
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), 2};
    const auto render = [&] {
        check(renderer.render(spec, settings, data, frame, {6, 6, 148, double(height / 2 - 12)}),
              "Disk benchmark render");
    };
    for (int index = 0; index < 5; ++index) {
        render();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int index = 0; index < 120; ++index) {
        render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 120;
}

int verify(const std::filesystem::path& output) {
    readings();
    int cases = 0;
    cdsdk::MockHost host;
    host.backgroundServicesEnabled = false;
    Renderer renderer;
    const CdCreateContext context{sizeof(context), 1, "com.cyberdesktop.disk.1x2", "disk-design", "", &host.api, &host};
    renderer.bind(context, [](uint32_t) {
    });
    for (const bool large : {false, true}) {
        const char* id = large ? "com.cyberdesktop.disk.2x2" : "com.cyberdesktop.disk.1x2";
        const auto folder = large ? L"disk-2x2" : L"disk-1x2";
        std::filesystem::create_directories(output / folder);
        const Spec spec{id, Kind::Disk, large ? 2 : 1, 2};
        for (const int theme : {0, 1, 2}) {
            for (const int cell : {72, 80, 88}) {
                for (const bool square : {false, true}) {
                    for (const double dpi : {1., 1.25, 1.5, 2.}) {
                        const int logicalWidth = cell * 2, logicalHeight = (square ? cell : cell * 5 / 4) * spec.rows;
                        const uint32_t width = uint32_t(std::ceil(logicalWidth * dpi)),
                                       height = uint32_t(std::ceil(logicalHeight * dpi));
                        std::vector<uint8_t> pixels(size_t(width) * height * 4);
                        const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                        const CdRect safe{6, 6, double(logicalWidth - 12), double(logicalHeight - 12)};
                        const auto layout = modernDiskLayout(large, safe.width, safe.height);
                        check(layout.usage.y + layout.usage.height < layout.track.y,
                              "Percentage and progress bar never overlap in either brick shape");
                        auto settings = palette(theme, id);
                        auto data = sample();
                        const auto render = [&] {
                            check(renderer.render(spec, settings, data, frame, safe), "Disk at real footprint and DPI");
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
                        const bool screenshot = cell == 80 && dpi == 2 && !square;
                        if (screenshot) {
                            const auto file = theme == 0   ? L"preview-light.png"
                                              : theme == 1 ? L"preview-dark.png"
                                                           : L"preview-color.png";
                            check(renderer.savePng(output / folder / file, frame), "Native disk preview saved");
                            if (theme == 0) {
                                check(renderer.savePng(output / folder / L"preview.png", frame),
                                      "Default disk preview saved");
                            }
                        }
                        const CdSettingValue warning{sizeof(warning), CD_SETTING_COLOR, "warning_color", 0xB65072FF};
                        check(settings.apply(&warning, 1) == CD_OK, "Warning color remains editable");
                        render();
                        check(pixels != original, "Warning color changes the high-usage bar and status");
                        settings = palette(theme, id);
                        data.free = data.total / 2;
                        render();
                        const auto healthy = pixels;
                        const CdSettingValue accent{sizeof(accent), CD_SETTING_COLOR, "accent", 0x347F55FF};
                        check(settings.apply(&accent, 1) == CD_OK,
                              "Original normal bar-color setting remains editable");
                        render();
                        check(pixels != healthy, "Original accent setting still changes normal disk visuals");
                        data.free = data.total;
                        render();
                        data.free = 0;
                        render();
                        data = {};
                        render();
                        check(pixels != original, "Unavailable disk shows placeholders rather than a false percentage");
                        if (screenshot && theme == 0) {
                            check(renderer.savePng(output / folder / L"unavailable.png", frame),
                                  "Unavailable disk example saved");
                        }
                        data.loading = true;
                        render();
                        settings = palette(theme, id);
                        const CdSettingValue english{sizeof(english), CD_SETTING_CHOICE, "language", 0, 0, "en"};
                        check(settings.apply(&english, 1) == CD_OK, "Existing language setting remains functional");
                        data = sample();
                        render();
                        if (screenshot && theme == 0) {
                            check(renderer.savePng(output / folder / L"english.png", frame),
                                  "English disk example saved");
                        }
                        check(std::none_of(host.subscriptions.begin(), host.subscriptions.end(),
                                           [](const auto& entry) {
                                               return entry.second.timer && entry.second.interval != 3.;
                                           }),
                              "Disk view adds no sampler or redraw timer");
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
    const auto small = benchmark(false), large = benchmark(true);
    const nlohmann::json report{{"passed", true},
                                {"cases", cases},
                                {"samples", 120},
                                {"gpuMeasured", false},
                                {"smallRenderReadbackWallMs", small},
                                {"largeRenderReadbackWallMs", large}};
    std::ofstream(output / (baseline ? "baseline.json" : "report.json")) << report.dump(2);
    std::cout << "PASS: " << cases << " disk layouts; render + readback wall " << small << " / " << large
              << " ms/frame\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
