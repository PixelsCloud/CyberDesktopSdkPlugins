#include <Windows.h>
#include <sdk/Appearance.h>
#include <sdk/Settings.h>
#include <sdk/services/Icons.h>
#include <sdk/tools/PreviewIcons.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/air-quality-suite/AirQuality.h"
using namespace airplugin;

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 3)
            return 2;
        const std::filesystem::path assets(argv[1]), output(argv[2]);
        std::filesystem::create_directories(output);
        cdsdk::PreviewIcons icons;
        CdServiceHostApi host{};
        host.input.media.base.struct_size = sizeof(host);
        host.input.media.base.abi_version = CD_PLUGIN_ABI_VERSION;
        host.query_service = [](void*, const char* name, uint32_t, void* out, uint32_t size) -> CdResult {
            if (std::string_view(name) != CD_SERVICE_ICONS || size < sizeof(CdIconsApi)) {
                return CD_ERROR_UNSUPPORTED;
            }
            *static_cast<CdIconsApi*>(out) = {
                sizeof(CdIconsApi), 1,
                [](void* context, const char* name, uint32_t color, const CdFrame* frame) -> CdResult {
                    return static_cast<cdsdk::PreviewIcons*>(context)->raster(name, color, frame);
                }};
            return CD_OK;
        };
        const CdCreateContext context{sizeof(CdCreateContext), 1,     "air-design", "preview", "",
                                      &host.input.media.base,  &icons};
        Renderer renderer(assets);
        renderer.bind(context);
        std::ofstream timings(output / "cpu-render-ms.csv");
        timings << "layout,palette,offline_cpu_render_ms\n";
        Snapshot sample;
        sample.valid = true;
        sample.city = "济南";
        sample.station = "示例监测站";
        sample.time = "2026-10-13 11:00:00";
        sample.aqi = 65;
        sample.dominant = "pm25";
        sample.pollutants = {65, 25, 34, 7, 3, 0};
        sample.sources = {{"Environmental Protection Department (山东省环境保护厅)", "https://example.org/epa"},
                          {"World Air Quality Index Project", "https://waqi.info/"}};
        sample.forecast = {{"2026-10-13", 37, 30, 44}, {"2026-10-14", 52, 44, 60}, {"2026-10-15", 61, 52, 75}};
        for (const Spec spec : std::array<Spec, 3>{{{"1x2", 1, 2}, {"1x4", 1, 4}, {"2x4", 2, 4}}}) {
            for (const auto palette : {"light", "dark", "color"}) {
                auto settings = defaults();
                const auto colors = std::string_view(palette) == "color"
                                        ? cdsdk::widgetFullColorPalette("com.cyberdesktop.airquality")
                                        : cdsdk::widgetThemePalette(std::string_view(palette) == "dark");
                settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                                 {"foreground", CD_SETTING_COLOR, colors.foreground},
                                 {"secondary", CD_SETTING_COLOR, colors.secondary},
                                 {"accent", CD_SETTING_COLOR, colors.accent},
                                 {"background_fill",
                                  CD_SETTING_CHOICE,
                                  0,
                                  0,
                                  colors.gradient ? "linear" : "solid",
                                  0,
                                  0,
                                  {"solid", "linear"}},
                                 {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd}});
                const uint32_t w = uint32_t(spec.columns * 80), h = uint32_t(spec.rows * 100);
                std::vector<uint8_t> pixels(size_t(w) * h * 16);
                CdFrame frame{sizeof(CdFrame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
                if (!renderer.renderReference(spec, settings, sample, false, frame,
                                              {6, 6, frame.width / frame.device_pixel_ratio - 12,
                                               frame.height / frame.device_pixel_ratio - 12}) ||
                    !renderer.savePng(output / (L"air-quality-" + wide(spec.id) + L"-" + wide(palette) + L".png"),
                                      frame)) {
                    return 3;
                }
                const auto start = std::chrono::steady_clock::now();
                for (int index = 0; index < 30; ++index) {
                    if (!renderer.render(spec, settings, sample, false, frame,
                                         {6, 6, frame.width / frame.device_pixel_ratio - 12,
                                          frame.height / frame.device_pixel_ratio - 12})) {
                        return 3;
                    }
                }
                timings << spec.id << ',' << palette << ','
                        << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() /
                               30
                        << '\n';
            }
        }
        auto settings = defaults();
        for (int severity = 0; severity < 6; ++severity) {
            sample.aqi = std::array<double, 6>{42, 78, 125, 175, 250, 350}[size_t(severity)];
            std::vector<uint8_t> pixels(308 * 198 * 4);
            CdFrame frame{sizeof(CdFrame), 308, 198, 308 * 4, pixels.size(), pixels.data(), 2};
            if (!renderer.renderReference({"1x2", 1, 2}, settings, sample, false, frame,
                                          {6, 6, frame.width / frame.device_pixel_ratio - 12,
                                           frame.height / frame.device_pixel_ratio - 12}) ||
                !renderer.savePng(output / (L"air-quality-level-" + std::to_wstring(severity) + L".png"), frame))
                return 4;
            if (severity == 2) {
                auto english = settings;
                const CdSettingValue language{sizeof(CdSettingValue), CD_SETTING_CHOICE, "language", 0, 0, "en"};
                english.apply(&language, 1);
                if (!renderer.renderReference({"1x2", 1, 2}, english, sample, false, frame,
                                              {6, 6, frame.width / frame.device_pixel_ratio - 12,
                                               frame.height / frame.device_pixel_ratio - 12}) ||
                    !renderer.savePng(output / "air-quality-sensitive-en.png", frame)) {
                    return 4;
                }
            }
        }
        std::cout << "9 layout designs and 6 severity previews exported\n";
        return 0;
    } catch (...) {
        return 5;
    }
}
