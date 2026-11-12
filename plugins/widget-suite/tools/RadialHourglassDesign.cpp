#include <Windows.h>
#include <sdk/Appearance.h>
#include <sdk/Images.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "plugins/hourglass-suite/Hourglass.h"
#include "plugins/widget-suite/Widget.h"

namespace {
void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

cdsdk::Settings palette(int theme) {
    auto settings = widgetplugin::defaults(widgetplugin::Kind::Radial);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.music.radial.2x2")
                                   : cdsdk::widgetThemePalette(theme == 1);
    const CdSettingValue values[]{{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
    check(settings.apply(values, uint32_t(std::size(values))) == CD_OK, "Palette accepted");
    return settings;
}

double benchmark(bool radial) {
    widgetplugin::Canvas music;
    hourglassplugin::Renderer glass;
    widgetplugin::Spectrum spectrum;
    spectrum.level.fill(.65f);
    spectrum.peak.fill(.85f);
    const widgetplugin::Spec spec{"com.cyberdesktop.music.radial.2x2", widgetplugin::Kind::Radial, 2, 2};
    auto settings = palette(0);
    hourglassplugin::Model model;
    model.advance(17, false);
    hourglassplugin::Options options;
    options.modern = true;
    options.style = cdsdk::widgetThemePalette(false);
    options.glow = 0;
    const unsigned w = 320, h = radial ? 400 : 200;
    std::vector<uint8_t> pixels(size_t(w) * h * 4);
    const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), 2};
    const CdRect safe{6, 6, 148, double(h / 2 - 12)};
    const auto render = [&] {
        check(radial ? music.render(spec, settings, spectrum, {}, {}, 1, {}, 0, frame, safe)
                     : glass.render(model, options, frame, safe),
              "Benchmark render");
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

int verify(const std::filesystem::path& output) {
    cdsdk::Images images;
    images.set("cover", L"external/CyberDesktopSdkPlugins/plugins/widget-suite/tools/assets/album-lake.png", 0, 256);
    const auto deadline = GetTickCount64() + 5000;
    while (images.pending() && GetTickCount64() < deadline) {
        images.poll();
        Sleep(1);
    }
    const auto cover = images.get("cover").image;
    check(bool(cover), "Bounded sample cover loaded");
    int cases = 0;
    for (int theme = 0; theme < 3; ++theme) {
        widgetplugin::Canvas music;
        hourglassplugin::Renderer glass;
        auto settings = palette(theme);
        for (int cell : {72, 80, 88}) {
            for (double dpi : {1., 1.25, 1.5, 2.}) {
                for (bool square : {false, true}) {
                    for (bool radial : {false, true}) {
                        const int lw = cell * 2,
                                  lh = radial ? (square ? cell * 2 : cell * 5 / 2) : (square ? cell : cell * 5 / 4);
                        const unsigned w = unsigned(std::ceil(lw * dpi)), h = unsigned(std::ceil(lh * dpi));
                        std::vector<uint8_t> pixels(size_t(w) * h * 4);
                        const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), dpi};
                        const CdRect safe{6, 6, double(lw - 12), double(lh - 12)};
                        hourglassplugin::Options options;
                        options.modern = true;
                        options.glow = 0;
                        options.style = theme == 2 ? cdsdk::widgetFullColorPalette(hourglassplugin::kPluginId)
                                                   : cdsdk::widgetThemePalette(theme == 1);
                        const widgetplugin::Spec spec{"com.cyberdesktop.music.radial.2x2", widgetplugin::Kind::Radial,
                                                      2, 2};
                        for (int state = 0; state < 4; ++state) {
                            widgetplugin::Spectrum spectrum;
                            for (size_t n = 0; n < spectrum.level.size(); ++n) {
                                spectrum.level[n] = state ? float(.5 + .4 * std::sin(n * .52)) : 0;
                                spectrum.peak[n] = state ? std::min(1.f, spectrum.level[n] + .13f) : 0;
                            }
                            widgetplugin::Media media;
                            media.title = L"山间来信";
                            media.source = state ? L"preview" : L"";
                            media.duration = state == 3 ? 0 : 258;
                            media.position = 102;
                            media.status = state == 2 ? CD_MEDIA_PAUSED : CD_MEDIA_PLAYING;
                            media.recordDegrees = state * 35;
                            if (state) {
                                media.cover.bitmap = cover;
                            }
                            hourglassplugin::Model model;
                            model.reset(state == 3 ? 3600 : 30);
                            model.advance(state == 2 ? 30.5 : 17, state == 2);
                            check(radial ? music.render(spec, settings, spectrum, {}, {}, 1, {}, 0, frame, safe, media)
                                         : glass.render(model, options, frame, safe),
                                  "Actual grid and DPI render");
                            if (radial && state == 1) {
                                const auto before = pixels;
                                media.recordDegrees += 70;
                                check(music.render(spec, settings, spectrum, {}, {}, 1, {}, 0, frame, safe, media) &&
                                          pixels != before,
                                      "Cover rotation changes the actual image");
                                media.recordDegrees -= 70;
                                check(music.render(spec, settings, spectrum, {}, {}, 1, {}, 0, frame, safe, media),
                                      "Cover pose restored");
                            }
                            for (unsigned y = 0; y < h; ++y) {
                                for (unsigned x = 0; x < w; ++x) {
                                    if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (lw - 6) * dpi ||
                                        y + .5 > (lh - 6) * dpi) {
                                        check(pixels[(size_t(y) * w + x) * 4 + 3] < 150,
                                              "Four sides retain six logical pixels");
                                    }
                                }
                            }
                            if (cell == 80 && dpi == 2 && !square && state == 1) {
                                const auto dir = output / (radial ? L"radial" : L"hourglass");
                                std::filesystem::create_directories(dir);
                                const auto name = theme == 0   ? L"preview-light.png"
                                                  : theme == 1 ? L"preview-dark.png"
                                                               : L"preview-color.png";
                                check(radial ? music.savePng((dir / name).wstring(), frame)
                                             : glass.savePng((dir / name).wstring(), frame),
                                      "Preview saved");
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
    check(argc >= 2, "Expected fixed output directory");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    const bool baseline = argc == 3 && std::wstring_view(argv[2]) == L"baseline";
    const int cases = baseline ? 0 : verify(output);
    const auto radial = benchmark(true), glass = benchmark(false);
    std::ofstream(output / (baseline ? "baseline.txt" : "report.txt"))
        << "cases=" << cases << "\nradialRenderReadbackMs=" << radial << "\nhourglassRenderReadbackMs=" << glass
        << "\ngpuMeasured=false\n";
    std::cout << "PASS " << cases << " renders; radial " << radial << " ms; hourglass " << glass
              << " ms (CPU render + readback, not GPU utilization)\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
