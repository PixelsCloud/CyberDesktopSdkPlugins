#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <tuple>
#include <vector>

#include "plugins/clock-suite/FlipClock.h"

namespace {
using namespace clockplugin;

CdColor color(uint32_t v) {
    return {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
}

void palette(Options& options, const Spec& spec, int theme) {
    options.appearance = theme == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(theme == 1);
    options.cardColor = color(options.appearance.surface);
    options.primary = color(options.appearance.foreground);
    options.secondary = color(options.appearance.secondary);
    options.accent = color(options.appearance.accent);
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || argc > 3) {
        return 2;
    }
    const std::filesystem::path root(argv[1]);
    std::filesystem::create_directories(root);
    FlipRenderer renderer;
    Renderer exporter;
    Spec spec{"flip.design", false, 2, 2, true};
    auto opts = options(defaults(spec), {43, 41, 36, 255});
    opts.language = "en";
    const Time time{2026, 11, 12, 4, 10, 28, 36, 0};
    if (argc == 3) {
        spec.rows = 2;
        spec.columns = 4;
        opts.fontFamily = "Arial";
        opts.reliefPercent = 0;
        std::vector<uint8_t> pixels(640 * 400 * 4);
        CdFrame frame{sizeof(frame), 640, 400, 640 * 4, pixels.size(), pixels.data(), 2};
        std::ofstream report(root / std::filesystem::path(argv[2]));
        report << "case,frames,render_readback_wall_ms_per_frame\n";
        for (const auto* design : {"pair", "digits"}) {
            opts.flipStyle = design;
            for (bool moving : {false, true}) {
                const auto run = [&](int i) {
                    const double p = moving ? .05 + (i % 48) * .9 / 48 : 1.;
                    const FlipPose pose{{FlipValue{11, 12, p}, FlipValue{59, 0, p}, FlipValue{59, 0, p}}};
                    return renderer.render(spec, opts, time, pose, frame, {6, 6, 308, 188});
                };
                for (int i = 0; i < 8; ++i) {
                    if (!run(i)) {
                        return 1;
                    }
                }
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < 120; ++i) {
                    if (!run(i)) {
                        return 1;
                    }
                }
                const auto ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                report << (opts.flipStyle == "digits" ? "digits_" : "") << (moving ? "rollover" : "idle_renderer")
                       << ",120," << ms / 120 << '\n';
            }
        }
        const auto cache = renderer.cacheUsage();
        report << "face_bytes,1," << cache.faceBytes << "\nprojection_bytes,1," << cache.projectionBytes
               << "\nprojection_allocations,1," << cache.projectionAllocations << '\n';
        return report ? 0 : 1;
    }

    constexpr uint32_t sheetWidth = 1952, sheetHeight = 688;
    std::vector<uint8_t> sheet(size_t(sheetWidth) * sheetHeight * 4);
    for (size_t i = 0; i < sheet.size(); i += 4) {
        sheet[i] = 48;
        sheet[i + 1] = 53;
        sheet[i + 2] = 59;
        sheet[i + 3] = 255;
    }
    const auto blit = [&](const std::vector<uint8_t>& pixels, uint32_t w, uint32_t h, uint32_t left, uint32_t top) {
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const auto src = (size_t(y) * w + x) * 4;
                const auto dst = (size_t(y + top) * sheetWidth + x + left) * 4;
                const double alpha = pixels[src + 3] / 255.;
                for (int c = 0; c < 3; ++c) {
                    sheet[dst + c] = uint8_t(pixels[src + c] + sheet[dst + c] * (1 - alpha));
                }
            }
        }
    };
    for (const auto [rows, columns, id, folder, left, top] :
         {std::tuple{1, 4, "com.cyberdesktop.clock.flip.1x4", "flip-1x4", 0, 0},
          std::tuple{2, 2, "com.cyberdesktop.clock.flip.2x2", "flip-2x2", 0, 200},
          std::tuple{2, 4, "com.cyberdesktop.clock.flip.2x4", "flip-2x4", 320, 200}}) {
        spec = {id, false, rows, columns, true};
        opts = options(defaults(spec), {});
        opts.language = "en";
        const uint32_t w = columns * 80 * 2, h = rows * 100 * 2;
        std::vector<uint8_t> pixels(size_t(w) * h * 4);
        CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), 2};
        const Rect safe{6, 6, double(w / 2 - 12), double(h / 2 - 12)};
        for (bool single : {false, true}) {
            opts.flipStyle = single ? "digits" : "pair";
            const std::string prefix = std::string(folder) + (single ? "-digits" : "");
            for (int theme = 0; theme < 3; ++theme) {
                palette(opts, spec, theme);
                const std::string name = prefix + "-" + (theme == 0 ? "light" : theme == 1 ? "dark" : "color");
                const FlipPose pose{{FlipValue{10, 10, 1}, FlipValue{28, 28, 1}, FlipValue{36, 36, 1}}};
                std::string error;
                if (!renderer.render(spec, opts, time, pose, frame, safe, &error) ||
                    !exporter.savePng((root / (name + ".png")).wstring(), frame, {0, 0, 0, 0})) {
                    std::cerr << error << '\n';
                    return 1;
                }
                if (theme < 2 && !single) {
                    blit(pixels, w, h, 16 + theme * 976 + left, 24 + top);
                }
            }
            palette(opts, spec, 0);
            for (int phase = 0; phase <= 20; ++phase) {
                const double progress = phase / 20.;
                const FlipPose pose{
                    {FlipValue{10, 11, progress}, FlipValue{28, 29, progress}, FlipValue{59, 0, progress}}};
                if (!renderer.render(spec, opts, time, pose, frame, safe) ||
                    !exporter.savePng((root / (prefix + "-phase-" + std::to_string(phase) + ".png")).wstring(), frame,
                                      {0, 0, 0, 0})) {
                    return 1;
                }
            }
            for (int phase = 0; phase <= 4; ++phase) {
                const FlipPose seconds{{FlipValue{10, 10, 1}, FlipValue{28, 28, 1}, FlipValue{59, 0, phase / 4.}}};
                if (!renderer.render(spec, opts, time, seconds, frame, safe) ||
                    !exporter.savePng((root / (prefix + "-seconds-" + std::to_string(phase) + ".png")).wstring(), frame,
                                      {0, 0, 0, 0})) {
                    return 1;
                }
            }
        }
    }
    const CdFrame review{sizeof(review), sheetWidth, sheetHeight, sheetWidth * 4, sheet.size(), sheet.data(), 2};
    if (!exporter.savePng((root / "review.png").wstring(), review, {0, 0, 0, 0})) {
        return 1;
    }
    std::cout << "Native precision flip clocks: 2 designs, 3 footprints, 3 palettes, 21 flip phases exported\n";
    return 0;
}
