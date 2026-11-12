#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "plugins/widget-suite/Widget.h"

namespace {
using namespace widgetplugin;

void check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

void toggle(cdsdk::Settings& settings, const char* id, bool enabled) {
    const CdSettingValue value{sizeof(value), CD_SETTING_TOGGLE, id, enabled};
    check(settings.apply(&value, 1) == CD_OK, "Matrix toggle accepted");
}

cdsdk::Settings appearance() {
    auto settings = defaults(Kind::RoundMatrix);
    toggle(settings, "show_background", false);
    toggle(settings, "peaks", false);
    const CdSettingValue colors[]{
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", 0x2468DAFF},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", 0x2468DAFF},
    };
    check(settings.apply(colors, 2) == CD_OK, "Matrix colors accepted");
    return settings;
}

void visibility(const std::filesystem::path& output) {
    Canvas canvas;
    for (const int columns : {4, 6, 8}) {
        for (const double dpi : {1., 1.25, 1.5, 2.}) {
            const Spec spec{"matrix-visibility", Kind::RoundMatrix, 1, columns};
            const uint32_t width = uint32_t(columns * 80 * dpi), height = uint32_t(100 * dpi);
            std::vector<uint8_t> pixels(size_t(width) * height * 4);
            const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
            auto settings = appearance();
            check(settings.at("show_inactive_dots").integer == 1, "Inactive dots remain visible by default");
            const auto render = [&](const Spectrum& signal) {
                check(canvas.render(spec, settings, signal, {}, {}, 1, {}, 0, frame, {}), "Matrix rendered");
            };
            render({});
            const auto visible = pixels;
            check(std::any_of(pixels.begin(), pixels.end(),
                              [](auto value) {
                                  return value != 0;
                              }),
                  "Silent matrix contains visible inactive dots");
            toggle(settings, "show_inactive_dots", false);
            render({});
            check(std::all_of(pixels.begin(), pixels.end(),
                              [](auto value) {
                                  return value == 0;
                              }),
                  "Hiding inactive dots leaves silence fully transparent");
            toggle(settings, "show_inactive_dots", true);
            render({});
            check(pixels == visible, "Inactive dots restore on the same cached surface");

            Spectrum full;
            full.level.fill(1);
            full.peak.fill(1);
            render(full);
            const auto lit = pixels;
            toggle(settings, "show_inactive_dots", false);
            render(full);
            check(pixels == lit, "Lit-dot antialiasing has no inactive-dot underlay or outline at any DPI");

            Spectrum signal;
            for (size_t band = 0; band < Spectrum::count; ++band) {
                signal.level[band] = .15f + float(band % 7) * .1f;
                signal.peak[band] = signal.level[band];
            }
            for (const bool shown : {true, false}) {
                toggle(settings, "show_inactive_dots", shown);
                render(signal);
                if (dpi == 1) {
                    const auto name = std::string(shown ? "visible-" : "hidden-") + std::to_string(columns) + "x1.png";
                    check(canvas.savePng((output / name).wstring(), frame), "Matrix example saved");
                }
            }
            toggle(settings, "show_background", true);
            render({});
            check(std::any_of(pixels.begin(), pixels.end(),
                              [](auto value) {
                                  return value != 0;
                              }),
                  "Inactive-dot switch preserves the optional panel background");
        }
    }
}

double benchmark(bool hidden) {
    Canvas canvas;
    auto settings = appearance();
    if (hidden) {
        toggle(settings, "show_inactive_dots", false);
    }
    const Spec spec{"matrix-benchmark", Kind::RoundMatrix, 1, 8};
    constexpr uint32_t width = 1280, height = 200;
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), 2};
    Spectrum signal;
    signal.level.fill(.5f);
    signal.peak.fill(.5f);
    for (int frameNumber = 0; frameNumber < 5; ++frameNumber) {
        check(canvas.render(spec, settings, signal, {}, {}, 1, {}, 0, frame, {}), "Benchmark warmup");
    }
    constexpr int samples = 120;
    const auto start = std::chrono::steady_clock::now();
    for (int frameNumber = 0; frameNumber < samples; ++frameNumber) {
        signal.level[frameNumber % Spectrum::count] = float(frameNumber % 9) / 9;
        check(canvas.render(spec, settings, signal, {}, {}, 1, {}, 0, frame, {}), "Benchmark rendered");
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / samples;
}
}  // namespace

int main(int argc, char** argv) try {
    check(argc == 3, "Usage: matrix-tests baseline|verify output-directory");
    const bool baseline = std::string_view(argv[1]) == "baseline";
    check(baseline || std::string_view(argv[1]) == "verify", "Unknown matrix test mode");
    const auto output = std::filesystem::u8path(argv[2]);
    std::filesystem::create_directories(output);
    if (!baseline) {
        visibility(output);
    }
    const auto visible = benchmark(false);
    const auto hidden = baseline ? 0. : benchmark(true);
    // This measures render + CPU readback wall time, not GPU execution time.
    std::cout << "{\"passed\":true,\"samples\":120,\"visible_render_readback_wall_ms\":" << visible
              << ",\"hidden_render_readback_wall_ms\":" << hidden << "}\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
