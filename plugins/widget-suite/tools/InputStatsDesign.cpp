#include <Windows.h>
#include <sdk/Appearance.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "plugins/widget-suite/ModernInputStats.h"
#include "plugins/widget-suite/Widget.h"
#include "tools/Runtime.h"

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 && argc != 3) {
        return 1;
    }
    using namespace widgetplugin;
    const Spec spec{"input-stats-1x4", Kind::InputStats, 1, 4};
    std::filesystem::create_directories(argv[1]);
    std::unique_ptr<cdsdk::MockHost> host;
    Canvas canvas;
    auto settings = defaults(spec.kind);
    const CdInputStats stats{sizeof(stats), CD_INPUT_STATS_ACTIVE, 20261014, 0, 14208, 3156, 328412, 105284, 0, 0, 0};
    std::vector<uint8_t> sample(640 * 160 * 4);
    const CdFrame benchmarkFrame{sizeof(CdFrame), 640, 160, 640 * 4, sample.size(), sample.data(), 2};
    const auto render = [&] {
        return canvas.render(spec, settings, {}, {}, {}, 1, {}, 0, benchmarkFrame, {6, 6, 308, 68}, {}, 0, stats);
    };
    for (int index = 0; index < 8; ++index) {
        if (!render()) {
            return 2;
        }
    }
    const auto cpu = [] {
        FILETIME created{}, exited{}, kernel{}, user{};
        GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
        return ((uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
               ((uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime);
    };
    const auto started = std::chrono::steady_clock::now();
    const auto cpuStarted = cpu();
    constexpr int samples = 240;
    for (int index = 0; index < samples; ++index) {
        if (!render()) {
            return 2;
        }
    }
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    const double cpuElapsed = double(cpu() - cpuStarted) / 10000.;
    const bool baseline = argc == 3 && std::wstring(argv[2]) == L"baseline";
    std::ofstream(std::filesystem::path(argv[1]) / (baseline ? "before.csv" : "after.csv"))
        << "samples,cpu_ms_per_frame,render_readback_wall_ms_per_frame,gpu_measured\n"
        << samples << ',' << cpuElapsed / samples << ',' << elapsed / samples << ",false\n";
    if (baseline) {
        std::cout << "Baseline render mean: " << elapsed / samples << " ms\n";
        return 0;
    }
    host = std::make_unique<cdsdk::MockHost>();
    host->backgroundServicesEnabled = false;
    const CdCreateContext context{sizeof(context), 1, spec.id, "input-stats-design", "", &host->api, host.get()};
    canvas.bind(context, {});
    const std::filesystem::path output(argv[1]);
    const std::filesystem::path package = argc == 3 ? std::filesystem::path(argv[2]) : std::filesystem::path();
    const std::array<const wchar_t*, 3> names{L"light", L"dark", L"color"};
    std::vector<uint8_t> sheet(640 * 600 * 4);
    int cases = 0;
    for (size_t theme = 0; theme < names.size(); ++theme) {
        const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.input.stats.1x4")
                                       : cdsdk::widgetThemePalette(theme == 1);
        auto themed = settings;
        const CdSettingValue values[]{
            {sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
            {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.surface},
            {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
            {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
            {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
        if (themed.apply(values, uint32_t(std::size(values))) != CD_OK) {
            return 4;
        }
        for (const int cell : {72, 80, 88}) {
            for (const double dpi : {1., 1.5, 2.}) {
                const int logicalWidth = cell * 4, logicalHeight = cell * 125 / 100;
                const uint32_t width = uint32_t(std::lround(logicalWidth * dpi)),
                               height = uint32_t(std::lround(logicalHeight * dpi));
                std::vector<uint8_t> pixels(size_t(width) * height * 4);
                const CdFrame frame{sizeof(CdFrame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                std::vector<uint8_t> original;
                for (const int scenario : {0, 1, 2, 3, 4, 5, 6, 7}) {
                    auto current = stats;
                    auto scenarioSettings = themed;
                    if (scenario == 1) {
                        current.keyboard_today = current.mouse_today = 0;
                    } else if (scenario == 2) {
                        current.keyboard_today = current.mouse_today = std::numeric_limits<uint64_t>::max();
                        current.keyboard_total = current.mouse_total = std::numeric_limits<uint64_t>::max();
                    } else if (scenario == 3) {
                        current.status = 0;
                    } else if (scenario == 4) {
                        current.status |= CD_INPUT_STATS_STORAGE_ERROR;
                    } else if (scenario >= 5) {
                        const CdSettingValue preference =
                            scenario == 5 ? CdSettingValue{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_total", 0}
                            : scenario == 6
                                ? CdSettingValue{sizeof(CdSettingValue), CD_SETTING_CHOICE, "language", 0, 0, "en"}
                                : CdSettingValue{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_background", 0};
                        if (scenarioSettings.apply(&preference, 1) != CD_OK) {
                            return 12;
                        }
                    }
                    if (!canvas.render(spec, scenarioSettings, {}, {}, {}, 1, {}, 0, frame,
                                       {6, 6, double(logicalWidth - 12), double(logicalHeight - 12)}, {}, 0, current)) {
                        return 5;
                    }
                    if (scenario == 0) {
                        original = pixels;
                    } else if (pixels == original) {
                        return 11;
                    }
                    ++cases;
                    if (cell == 80 && theme == 0 && dpi == 2 && scenario == 2 &&
                        !canvas.savePng((output / L"long-counts.png").wstring(), frame)) {
                        return 10;
                    }
                    if (cell == 80 && scenario == 0 && dpi == 2) {
                        if (!canvas.savePng((output / (std::wstring(names[theme]) + L".png")).wstring(), frame)) {
                            return 6;
                        }
                        std::copy(pixels.begin(), pixels.end(), sheet.begin() + theme * pixels.size());
                        if (!package.empty()) {
                            if (!canvas.savePng(
                                    (package / (L"preview-" + std::wstring(names[theme]) + L".png")).wstring(),
                                    frame) ||
                                (theme == 0 && !canvas.savePng((package / L"preview.png").wstring(), frame))) {
                                return 7;
                            }
                        }
                    }
                }
                const auto layout = arrangeInputStats(logicalWidth - 12, logicalHeight - 12);
                for (const auto& column : layout.columns) {
                    if (column.icon.x < 0 || column.total.y + column.total.height > logicalHeight - 12 ||
                        column.total.x + column.total.width > logicalWidth - 12 ||
                        column.count.y < column.title.y + column.title.height) {
                        return 8;
                    }
                }
            }
        }
    }
    const CdFrame contact{sizeof(CdFrame), 640, 600, 640 * 4, sheet.size(), sheet.data(), 2};
    if (!canvas.savePng((output / L"input-stats-themes.png").wstring(), contact)) {
        return 9;
    }
    std::cout << cases << " input-statistics theme/DPI/state renders passed; mean " << elapsed / samples << " ms\n";
    std::ofstream(output / "layout.txt")
        << "Footprint: 4 columns x 1 row. Cell widths: 72 / 80 / 88 logical px; height 125%.\nTop: 6px; right: 6px; "
           "bottom: 6px; left: 6px (logical).\nCPU benchmark: fixed 320x80, DPR 2, no host icon service; GPU not "
           "measured.\n";
}
