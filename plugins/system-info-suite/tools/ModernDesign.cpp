#include <sdk/Appearance.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "plugins/system-info-suite/Monitor.h"

namespace {
void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

monitorplugin::Options palette(int theme, const char* id) {
    monitorplugin::Options result;
    result.modern = true;
    result.fontFamily = "Segoe UI";
    result.appearance = theme == 2 ? cdsdk::widgetFullColorPalette(id) : cdsdk::widgetThemePalette(theme == 1);
    result.appearance.radius = 14;
    return result;
}

double benchmark(bool wide) {
    monitorplugin::Renderer renderer;
    const monitorplugin::Spec spec{wide ? "com.cyberdesktop.systeminfo.1x4" : "com.cyberdesktop.systeminfo.2x2",
                                   wide ? 1 : 2, wide ? 4 : 2};
    const auto options = palette(0, spec.id);
    const unsigned w = wide ? 640 : 320, h = wide ? 200 : 400;
    std::vector<uint8_t> pixels(size_t(w) * h * 4);
    const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), 2};
    const CdRect safe{6, 6, double(w / 2 - 12), double(h / 2 - 12)};
    const auto render = [&] {
        check(renderer.render(spec, options, {18, 74, 27, 75, 15}, frame, safe), "Benchmark render");
    };
    for (int n = 0; n < 5; ++n) {
        render();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int n = 0; n < 100; ++n) {
        render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 100;
}

void alignment(const std::vector<uint8_t>& pixels, unsigned w, unsigned h, double dpi, CdRect safe,
               const monitorplugin::Options& options, bool wide) {
    const int columns = wide ? 4 : 2;
    const double cw = safe.width / columns, rh = safe.height / (wide ? 1 : 2);
    const auto surface = options.appearance.surface;
    for (int item = 0; item < 4; ++item) {
        const double ox = safe.x + (item % columns) * cw, oy = safe.y + (item / columns) * rh;
        int top = int(h), bottom = -1, labelTop = int(h), labelBottom = -1, dialBottom = -1;
        std::vector<bool> contentRows(h, false);
        for (int y = int(std::ceil((oy + 2) * dpi)); y < int((oy + rh - 2) * dpi); ++y) {
            for (int x = int(std::ceil((ox + 4) * dpi)); x < int((ox + cw - 4) * dpi); ++x) {
                const double px = (x + .5) / dpi, py = (y + .5) / dpi;
                const double radius = options.appearance.radius + 1;
                if ((px < safe.x + radius || px > safe.x + safe.width - radius) &&
                    (py < safe.y + radius || py > safe.y + safe.height - radius)) {
                    continue;
                }
                const auto* p = &pixels[(size_t(y) * w + x) * 4];
                const int difference = std::max({std::abs(int(p[0]) - int(surface >> 24)),
                                                 std::abs(int(p[1]) - int((surface >> 16) & 255)),
                                                 std::abs(int(p[2]) - int((surface >> 8) & 255))});
                if (p[3] > 250 && difference > 8) {
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                    contentRows[size_t(y)] = true;
                }
                if (y > (oy + rh * .73) * dpi && p[3] > 250 && difference > 24) {
                    labelTop = std::min(labelTop, y);
                    labelBottom = std::max(labelBottom, y);
                }
            }
        }
        const double marginTop = top / dpi - oy, marginBottom = oy + rh - (bottom + 1) / dpi;
        check(bottom >= top && labelBottom >= labelTop, "Visible dial and caption present");
        // The first caption row can contain only a faint antialiased fringe.
        for (int y = labelTop - 3; y >= top; --y) {
            if (contentRows[size_t(y)]) {
                dialBottom = y;
                break;
            }
        }
        const double unit = std::min(cw / (wide ? 77 : 74), rh / (wide ? 88 : 94));
        const double gap = (labelTop - dialBottom - 1) / dpi;
        if (dialBottom < top || gap < 2 * unit || gap > 10 * unit + 1 / dpi) {
            std::cerr << "Gap item=" << item << " gap=" << gap << " unit=" << unit << " dpi=" << dpi
                      << " label=" << labelTop << " dial=" << dialBottom << '\n';
        }
        check(dialBottom >= top && gap >= 2 * unit && gap <= 10 * unit + 1 / dpi,
              "Dial and caption remain a compact group with approximately six-pixel spacing");
        if (std::abs(marginTop - marginBottom) > 2) {
            std::cerr << "Margins item=" << item << " top=" << marginTop << " bottom=" << marginBottom << " dpi=" << dpi
                      << '\n';
            throw std::runtime_error("Dial and caption group has unequal top/bottom visible margins");
        }
    }
}

int verify(const std::filesystem::path& output) {
    int cases = 0;
    for (bool wide : {true, false}) {
        const monitorplugin::Spec spec{wide ? "com.cyberdesktop.systeminfo.1x4" : "com.cyberdesktop.systeminfo.2x2",
                                       wide ? 1 : 2, wide ? 4 : 2};
        monitorplugin::Renderer renderer;
        for (int theme = 0; theme < 3; ++theme) {
            for (int cell : {72, 80, 88}) {
                for (bool square : {false, true}) {
                    for (double dpi : {1., 1.25, 1.5, 2.}) {
                        const int lw = spec.columns * cell, lh = spec.rows * (square ? cell : cell * 5 / 4);
                        const unsigned w = unsigned(std::ceil(lw * dpi)), h = unsigned(std::ceil(lh * dpi));
                        std::vector<uint8_t> pixels(size_t(w) * h * 4);
                        const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), dpi};
                        const CdRect safe{6, 6, double(lw - 12), double(lh - 12)};
                        auto options = palette(theme, spec.id);
                        for (int state = 0; state < 5; ++state) {
                            options.language = state == 4 ? "en" : "zh-CN";
                            options.appearance.background = state != 3;
                            const monitorplugin::Values value = state == 0 ? monitorplugin::Values{18, 74, 27, 75, 15}
                                                                : state == 1
                                                                    ? monitorplugin::Values{100, 100, 100, 150, 15}
                                                                : state == 2 ? monitorplugin::Values{0, 0, 0, 0, 0}
                                                                : state == 3 ? monitorplugin::Values{0, 0, 0, 0, 15}
                                                                             : monitorplugin::Values{18, 74, 27, 0, 7};
                            check(renderer.render(spec, options, value, frame, safe), "Actual grid/DPI/theme render");
                            for (unsigned y = 0; y < h; ++y) {
                                for (unsigned x = 0; x < w; ++x) {
                                    if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (lw - 6) * dpi ||
                                        y + .5 > (lh - 6) * dpi) {
                                        check(pixels[(size_t(y) * w + x) * 4 + 3] < 150,
                                              "Four sides retain six logical pixels");
                                    }
                                }
                            }
                            if (state == 0) {
                                try {
                                    alignment(pixels, w, h, dpi, safe, options, wide);
                                } catch (...) {
                                    renderer.savePng((output / L"alignment-failure.png").wstring(), frame,
                                                     {0, 0, 0, 0});
                                    throw;
                                }
                            }
                            if (cell == 80 && !square && dpi == 2 && state < 2) {
                                const auto directory = output / (wide ? L"4x1" : L"2x2");
                                std::filesystem::create_directories(directory);
                                const std::wstring name = state == 1   ? L"maximum.png"
                                                          : theme == 0 ? L"preview-light.png"
                                                          : theme == 1 ? L"preview-dark.png"
                                                                       : L"preview-color.png";
                                check(renderer.savePng((directory / name).wstring(), frame, {0, 0, 0, 0}),
                                      "Native preview saved");
                            }
                            ++cases;
                        }
                    }
                }
            }
        }
    }
    return cases;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc >= 2, "Fixed output directory required");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    const bool baseline = argc == 3 && std::wstring_view(argv[2]) == L"baseline";
    const int cases = baseline ? 0 : verify(output);
    const double wide = benchmark(true), square = benchmark(false);
    std::ofstream(output / (baseline ? "baseline.txt" : "report.txt"))
        << "cases=" << cases << "\nwideRenderReadbackMs=" << wide << "\nsquareRenderReadbackMs=" << square
        << "\ngpuMeasured=false\n";
    std::cout << "PASS " << cases << " renders; 4x1 " << wide << " ms; 2x2 " << square
              << " ms (CPU render + readback)\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
