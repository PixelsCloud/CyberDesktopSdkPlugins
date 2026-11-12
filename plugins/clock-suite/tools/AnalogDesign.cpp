#include <CyberCanvas/Image.h>
#include <sdk/Appearance.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "plugins/clock-suite/Clock.h"
#include "plugins/clock-suite/ModernAnalog.h"
#include "sdk/Canvas.h"

namespace {
using namespace clockplugin;

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

Options themed(Spec spec, int theme) {
    auto settings = defaults(spec);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(theme == 1);
    settings.define(
        {{"background", CD_SETTING_COLOR, colors.surface},
         {"background_fill", CD_SETTING_CHOICE, 0, 0, colors.gradient ? "linear" : "solid", 0, 0, {"solid", "linear"}},
         {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd},
         {"foreground", CD_SETTING_COLOR, colors.foreground},
         {"secondary", CD_SETTING_COLOR, colors.secondary},
         {"accent", CD_SETTING_COLOR, colors.accent},
         {"background_corner_radius", CD_SETTING_INTEGER, 14, 0, "", 0, 32}});
    return options(settings, {32, 34, 38, 255});
}

void validate(const std::array<Spec, 3>& specs) {
    Renderer renderer;
    int count = 0;
    for (const auto spec : specs) {
        for (int cell : {72, 80, 88}) {
            const int w = cell * spec.columns, h = cell * 5 / 4 * spec.rows;
            const Rect safe{6, 6, double(w - 12), double(h - 12)};
            for (double dpi : {1., 1.5, 2.}) {
                std::vector<uint8_t> pixels(size_t(w * dpi) * size_t(h * dpi) * 4);
                CdFrame frame{sizeof(frame),
                              uint32_t(w * dpi),
                              uint32_t(h * dpi),
                              uint32_t(w * dpi) * 4,
                              pixels.size(),
                              pixels.data(),
                              dpi};
                for (int theme = 0; theme < 3; ++theme) {
                    for (int variant = 0; variant < 4; ++variant) {
                        auto opts = themed(spec, theme);
                        Time time{2026,
                                  11,
                                  12,
                                  4,
                                  variant == 0 ? 0 : variant == 1 ? 10 : 23,
                                  variant == 0 ? 15 : variant == 1 ? 8 : 59,
                                  37,
                                  500};
                        if (variant == 1) {
                            opts.date = opts.weekday = opts.seconds = false;
                        } else if (variant == 2) {
                            opts.language = "en";
                            opts.twelveHour = true;
                            opts.dateFormat = "short";
                            opts.sizePercent = 70;
                            opts.smooth = true;
                        } else if (variant == 3) {
                            opts.appearance.background = false;
                            opts.dateFormat = "long";
                            opts.language = "zh-TW";
                        }
                        const auto g = modernAnalogLayout(spec, opts, safe.width, safe.height);
                        check(g.dial.width == g.dial.height, "Analog dial must remain circular");
                        for (auto rect : {g.dial, g.time, g.date, g.weekday}) {
                            check(rect.x >= 0 && rect.y >= 0 && rect.x + rect.width <= safe.width + .01 &&
                                      rect.y + rect.height <= safe.height + .01,
                                  "Analog content must remain within its panel");
                        }
                        check(renderer.render(spec, opts, time, frame, safe), "Analog render failed");
                        bool margins = true, premultiplied = true;
                        for (uint32_t y = 0; y < frame.height; ++y) {
                            for (uint32_t x = 0; x < frame.width; ++x) {
                                const auto* p = pixels.data() + size_t(y) * frame.stride + x * 4;
                                premultiplied &= p[0] <= p[3] && p[1] <= p[3] && p[2] <= p[3];
                                if (x < 6 * dpi || y < 6 * dpi || x >= frame.width - 6 * dpi ||
                                    y >= frame.height - 6 * dpi) {
                                    margins &= p[3] <= 90 && p[0] == 0 && p[1] == 0 && p[2] == 0;
                                }
                            }
                        }
                        check(margins && premultiplied, "Analog violated six-pixel margins or alpha");
                        if (opts.appearance.background) {
                            const auto alpha = [&](uint32_t x, uint32_t y) {
                                return pixels[size_t(y) * frame.stride + x * 4 + 3];
                            };
                            check(alpha(uint32_t(6 * dpi), frame.height / 2) > 200 &&
                                      alpha(frame.width - uint32_t(6 * dpi) - 1, frame.height / 2) > 200 &&
                                      alpha(frame.width / 2, uint32_t(6 * dpi)) > 200 &&
                                      alpha(frame.width / 2, frame.height - uint32_t(6 * dpi) - 1) > 200,
                                  "Analog panel must begin exactly six pixels from every tile edge");
                        }
                        int left = int(frame.width), right = -1;
                        const auto color = opts.appearance.foreground;
                        for (int y = int((safe.y + g.time.y) * dpi); y < int((safe.y + g.time.y + g.time.height) * dpi);
                             ++y) {
                            for (int x = int((safe.x + g.time.x) * dpi);
                                 x < int((safe.x + g.time.x + g.time.width) * dpi); ++x) {
                                const auto* p = pixels.data() + size_t(y) * frame.stride + size_t(x) * 4;
                                if (p[3] == 255 && std::abs(int(p[0]) - int(color >> 24)) < 3 &&
                                    std::abs(int(p[1]) - int((color >> 16) & 255)) < 3 &&
                                    std::abs(int(p[2]) - int((color >> 8) & 255)) < 3) {
                                    left = std::min(left, x);
                                    right = std::max(right, x);
                                }
                            }
                        }
                        check(right >= left, "Analog digital readout is missing");
                        if (spec.rows == 2) {
                            check(
                                std::abs((left + right + 1) / (2 * dpi) - (safe.x + g.time.x + g.time.width / 2)) < 1.5,
                                "Tall clock readout not centered");
                        }
                        const auto before = pixels;
                        check(renderer.render(spec, opts, time, frame, safe) && before == pixels,
                              "Unchanged analog frame is unstable");
                        ++count;
                    }
                }
            }
        }
    }
    std::cout << "PASS " << count << " analog grid/DPI/palette/options renders\n";
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc != 4) {
        return 1;
    }
    using namespace clockplugin;
    const std::filesystem::path output(argv[1]), source(argv[2]);
    std::filesystem::create_directories(output);
    const bool baseline = std::wstring(argv[3]) == L"baseline";
    const std::array<Spec, 3> specs{Spec{"com.cyberdesktop.clock.analog.1x4", true, 1, 4},
                                    Spec{"com.cyberdesktop.clock.analog.1x2", true, 1, 2},
                                    Spec{"com.cyberdesktop.clock.analog.2x2", true, 2, 2}};
    const std::array<const char*, 3> folders{"analog-1x4", "analog-1x2", "analog-2x2"}, modes{"light", "dark", "color"};
    const std::array<const wchar_t*, 3> names{L"默认.亮", L"默认.暗", L"默认.彩"};
    std::array<std::array<std::shared_ptr<const cybercanvas::ImageData>, 3>, 3> images;
    Renderer renderer;
    std::ofstream timing(output / (baseline ? "cpu-before.csv" : "cpu-after.csv"));
    timing << "size,theme,cpu_wic_ms_per_frame\n";
    for (size_t column = 0; column < 3; ++column) {
        for (size_t row = 0; row < 3; ++row) {
            const auto spec = specs[row];
            const auto opts = themed(spec, int(column));
            const uint32_t w = spec.columns * 80, h = spec.rows * 100;
            std::vector<uint8_t> pixels(size_t(w) * h * 16);
            CdFrame frame{sizeof(frame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
            const Rect safe{6, 6, double(w - 12), double(h - 12)};
            Time time{2026, 11, 12, 4, 10, 8, 37, 0};
            check(renderer.render(spec, opts, time, frame, safe), "Preview render failed");
            const auto start = std::chrono::steady_clock::now();
            for (int repeat = 0; repeat < 40; ++repeat) {
                time.millisecond = (repeat * 25) % 1000;
                check(renderer.render(spec, opts, time, frame, safe), "Timing render failed");
            }
            timing << folders[row] << ',' << modes[column] << ','
                   << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 40
                   << '\n';
            if (!baseline) {
                const auto file = output / (std::string(folders[row]) + "-" + modes[column] + ".png");
                check(renderer.savePng(file.wstring(), frame, {}), "Preview save failed");
                std::filesystem::copy_file(file,
                                           source / folders[row] / (std::string("preview-") + modes[column] + ".png"),
                                           std::filesystem::copy_options::overwrite_existing);
                if (column == 0) {
                    std::filesystem::copy_file(file, source / folders[row] / "preview.png",
                                               std::filesystem::copy_options::overwrite_existing);
                }
            }
            for (size_t p = 0; p < pixels.size(); p += 4) {
                std::swap(pixels[p], pixels[p + 2]);
            }
            images[column][row] = cybercanvas::ImageData::fromPremultipliedBgra(w * 2, h * 2, std::move(pixels));
        }
    }
    constexpr uint32_t w = 1120, h = 640;
    std::vector<uint8_t> pixels(size_t(w) * h * 16);
    CdFrame frame{sizeof(frame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
    cdsdk::Canvas board;
    {
        auto painting = board.frame(frame);
        board.box(0, 0, w, h, 0, 0xDDE1E6FF);
        board.text(L"模拟时钟 · 原生主题", 23, {24, 12, 1072, 34}, 0x202226FF, false, true);
        board.text(L"2×1 / 4×1 / 2×2 · 真实占格 · 四边各 6px", 12, {24, 54, 1072, 22}, 0x626A76FF, false);
        for (size_t column = 0; column < 3; ++column) {
            const double x = 20 + double(column) * 360;
            board.text(names[column], 17, {x, 84, 360, 28}, 0x202226FF);
            board.text(L"4×1", 11, {x, 116, 360, 18}, 0x626A76FF);
            board.image(*images[column][0], {x + 20, 140, 320, 100});
            board.text(L"2×1", 11, {x, 260, 180, 18}, 0x626A76FF);
            board.text(L"2×2", 11, {x + 180, 260, 180, 18}, 0x626A76FF);
            board.image(*images[column][1], {x + 5, 290, 160, 100});
            board.image(*images[column][2], {x + 185, 290, 160, 200});
        }
        board.text(L"面板 148×88 / 308×88 / 148×188 px · 原生矢量绘制", 12, {24, 540, 1072, 24}, 0x626A76FF);
        painting.finish();
    }
    check(board.save((output / (baseline ? "analog-before.png" : "analog-themes.png")).wstring(), frame),
          "Board save failed");
    if (!baseline) {
        validate(specs);
    }
    std::cout << "PASS nine analog previews and CPU WIC timings; GPU utilization not measured\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
}
