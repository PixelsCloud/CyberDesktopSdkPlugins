#include <sdk/Appearance.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/widget-suite/Widget.h"

namespace {
using namespace widgetplugin;

struct Layout {
    const char* folder;
    Spec spec;
};

constexpr std::array<Layout, 3> kLayouts{{{"spectrum-1x4", {"com.cyberdesktop.spectrum", Kind::Bars, 1, 4}},
                                          {"spectrum-1x6", {"com.cyberdesktop.music.spectrum.1x6", Kind::Wide, 1, 6}},
                                          {"spectrum-1x8", {"com.cyberdesktop.music.spectrum.1x8", Kind::Wide, 1, 8}}}};

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void toggle(cdsdk::Settings& settings, const char* id, bool enabled) {
    const CdSettingValue value{sizeof(value), CD_SETTING_TOGGLE, id, enabled};
    check(settings.apply(&value, 1) == CD_OK, "apply bar toggle");
}

cdsdk::Settings settingsFor(const Layout& layout, const std::string& theme) {
    auto settings = defaults(layout.spec.kind);
    const auto palette =
        theme == "color" ? cdsdk::widgetFullColorPalette(layout.spec.id) : cdsdk::widgetThemePalette(theme == "dark");
    const CdSettingValue colors[]{
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", palette.foreground},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", palette.accent},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", palette.secondary},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "background", palette.surface},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", palette.gradientEnd}};
    check(settings.apply(colors, uint32_t(std::size(colors))) == CD_OK, "apply actual theme colors");
    return settings;
}

void rendering(const std::filesystem::path& output) {
    Canvas canvas;
    Spectrum held;
    held.level.fill(.6f);
    held.peak.fill(.8f);
    std::ofstream report(output / "bars.csv");
    report << "columns,dpi,visible_bars,pitch_logical_px,max_gap_logical_px,cpu_render_mean_ms\n";
    int previousCount = 0;
    for (const auto& layout : kLayouts) {
        const auto directory = output / layout.folder;
        std::filesystem::create_directories(directory);
        int layoutCount = 0;
        for (const double dpi : {1., 1.5, 2.}) {
            const uint32_t w = uint32_t(layout.spec.columns * 80 * dpi), h = uint32_t(100 * dpi);
            std::vector<uint8_t> pixels(size_t(w) * h * 4);
            const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), dpi};
            const CdRect safe{6, 6, w / dpi - 12, h / dpi - 12};
            auto settings = settingsFor(layout, "light");
            toggle(settings, "show_background", false);
            toggle(settings, "peaks", false);
            check(canvas.render(layout.spec, settings, held, {}, {}, 1, {}, 0, frame, safe), "native bars render");
            const uint32_t row = uint32_t(78 * dpi);
            int bars = 0;
            uint32_t maxGap = 0, gap = 0;
            bool inBar = false, seen = false;
            for (uint32_t x = 0; x < w; ++x) {
                const bool lit = pixels[(size_t(row) * w + x) * 4 + 3] > 127;
                if (lit && !inBar) {
                    ++bars;
                    if (seen) {
                        maxGap = std::max(maxGap, gap);
                    }
                    seen = true;
                }
                gap = lit ? 0 : gap + 1;
                inBar = lit;
            }
            if (layoutCount == 0) {
                layoutCount = bars;
            }
            check(bars == layoutCount, "DPI changes do not merge adjacent bars or lose visible columns");
            check(bars > 63, "actual rendered linear spectrum remains denser than the original 63 columns");
            check(double(maxGap) / dpi <= 2, "actual visible gaps stay narrow at every DPI");
            if (dpi == 1) {
                check(bars > previousCount, "wider layouts increase density instead of widening existing bars");
                previousCount = bars;
            }
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    if (x < 6 * dpi || y < 6 * dpi || x >= w - 6 * dpi || y >= h - 6 * dpi) {
                        check(pixels[(size_t(y) * w + x) * 4 + 3] == 0,
                              "six logical pixels remain clear on every side");
                    }
                }
            }
            const auto start = std::chrono::steady_clock::now();
            for (int tick = 0; tick < 30; ++tick) {
                check(canvas.render(layout.spec, settings, held, {}, {}, 1, {}, 0, frame, safe),
                      "bounded render sampling");
            }
            const double mean =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 30;
            report << layout.spec.columns << ',' << dpi << ',' << bars << ',' << (w / dpi - 30) / bars << ','
                   << maxGap / dpi << ',' << mean << '\n';
        }
        Spectrum demo;
        for (size_t i = 0; i < Spectrum::count; ++i) {
            demo.level[i] = float(.07 + .35 * std::exp(-std::pow((double(i) - 12) / 7, 2)) +
                                  .27 * std::exp(-std::pow((double(i) - 33) / 2, 2)));
            demo.peak[i] = std::min(1.f, demo.level[i] + .08f);
        }
        for (const std::string theme : {"light", "dark", "color"}) {
            auto settings = settingsFor(layout, theme);
            toggle(settings, "show_background", true);
            toggle(settings, "peaks", true);
            const uint32_t w = uint32_t(layout.spec.columns * 80 * 1.5), h = 150;
            std::vector<uint8_t> pixels(size_t(w) * h * 4);
            const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), 1.5};
            check(canvas.render(layout.spec, settings, demo, {}, {}, 1, {}, 0, frame, {6, 6, w / 1.5 - 12, 88}),
                  "native theme preview");
            check(canvas.savePng((directory / ("preview-" + theme + ".png")).wstring(), frame), "save actual preview");
        }
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 2, "pass the fixed Testing/bar-spectrum path");
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        rendering(output);
        std::cout << "PASS: denser adaptive bars, narrow gaps, theme previews and six-pixel DPI margins.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
