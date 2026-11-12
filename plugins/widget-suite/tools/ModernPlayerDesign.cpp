#include <CyberGlass/Icons.h>
#include <Windows.h>
#include <sdk/Appearance.h>
#include <sdk/Images.h>
#include <sdk/services/Icons.h>
#include <sdk/tools/Runtime.h>

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "plugins/widget-suite/ModernPlayer.h"
#include "plugins/widget-suite/Widget.h"

namespace {
using namespace widgetplugin;

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

CdResult CD_CALL rasterIcon(void*, const char* name, uint32_t rgba, const CdFrame* frame) {
    QImage image(frame->rgba, int(frame->width), int(frame->height), int(frame->stride),
                 QImage::Format_RGBA8888_Premultiplied);
    image.setDevicePixelRatio(frame->device_pixel_ratio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    cyberglass::icons::paint(
        painter, {0, 0, frame->width / frame->device_pixel_ratio, frame->height / frame->device_pixel_ratio},
        QString::fromLatin1(name), QColor((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255));
    return CD_OK;
}

CdResult CD_CALL queryService(void* context, const char* name, uint32_t version, void* output, uint32_t capacity) {
    if (std::strcmp(name, CD_SERVICE_ICONS) == 0 && version == 1 && capacity >= sizeof(CdIconsApi)) {
        const CdIconsApi icons{sizeof(icons), 1, rasterIcon};
        std::memcpy(output, &icons, sizeof(icons));
        return CD_OK;
    }
    return cdsdk::MockHost::queryService(context, name, version, output, capacity);
}

cdsdk::Settings palette(int theme, const char* id) {
    auto result = defaults(Kind::Player);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette(id) : cdsdk::widgetThemePalette(theme == 1);
    const CdSettingValue values[]{
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.gradientEnd},
        {sizeof(CdSettingValue), CD_SETTING_CHOICE, "background_fill", 0, 0, colors.gradient ? "linear" : "solid"},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
    check(result.apply(values, uint32_t(std::size(values))) == CD_OK, "Theme accepted");
    return result;
}

void bind(Canvas& canvas, cdsdk::MockHost& host, Spec spec, std::function<void(uint32_t)> action = {}) {
    host.backgroundServicesEnabled = false;
    host.extended.query_service = queryService;
    const CdCreateContext context{sizeof(context), 1, spec.id, "player-design", "", &host.api, &host};
    canvas.bind(context, std::move(action));
}

Media example(const std::shared_ptr<const cybercanvas::ImageData>& cover) {
    Media result;
    result.source = L"QQMusic.exe";
    result.title = L"一生与你擦肩而过 (DJ版)";
    result.artist = L"阿悠悠";
    result.album = L"一生与你擦肩而过";
    result.position = 55;
    result.duration = 191;
    result.status = CD_MEDIA_PLAYING;
    result.controls = CD_MEDIA_CAN_PREVIOUS | CD_MEDIA_CAN_TOGGLE | CD_MEDIA_CAN_NEXT | CD_MEDIA_CAN_SEEK;
    result.cover.bitmap = cover;
    return result;
}

double benchmark(Spec spec, const std::shared_ptr<const cybercanvas::ImageData>& cover) {
    cdsdk::MockHost host;
    Canvas canvas;
    bind(canvas, host, spec);
    auto settings = palette(0, spec.id);
    auto media = example(cover);
    const unsigned w = spec.columns * 160, h = spec.rows * 200;
    std::vector<uint8_t> pixels(size_t(w) * h * 4);
    const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), 2};
    const CdRect safe{6, 6, double(w / 2 - 12), double(h / 2 - 12)};
    const auto render = [&] {
        check(canvas.render(spec, settings, {}, {}, {}, 1, {}, 0, frame, safe, media), "Player benchmark frame");
    };
    for (int n = 0; n < 5; ++n) {
        render();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int n = 0; n < 100; ++n) {
        media.recordDegrees = n * .6;
        render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 100;
}

void captionCases() {
    Media value;
    value.title = L" 一生与你擦肩而过 (DJ版) ";
    value.artist = L"阿悠悠";
    auto caption = modernPlayerCaption(value);
    check(caption.title == L"一生与你擦肩而过" && caption.suffix == L"(DJ版)" && caption.detail == L"DJ版 · 阿悠悠",
          "DJ suffix retains information in the secondary line");
    value.title = L"Song (Live (2024))";
    caption = modernPlayerCaption(value);
    check(caption.title == L"Song" && caption.suffix == L"(Live (2024))",
          "Nested suffix is not split at the inner pair");
    value.title = L"歌曲（现场版）";
    check(modernPlayerCaption(value).suffix == L"（现场版）", "Full-width suffix retained");
    value.title = L"(Only title)";
    check(modernPlayerCaption(value).title == value.title, "A parenthesized title remains a title");
    value.title = L"Song ( )";
    check(modernPlayerCaption(value).title == value.title, "An empty suffix is not treated as metadata");
}

void centeredText(const std::vector<uint8_t>& pixels, unsigned width, unsigned height, double dpi, CdRect safe,
                  CdRect area, uint32_t ink) {
    int left = int(width), right = -1;
    for (int y = std::max(0, int((safe.y + area.y) * dpi));
         y < std::min(int(height), int(std::ceil((safe.y + area.y + area.height) * dpi))); ++y) {
        for (int x = std::max(0, int((safe.x + area.x) * dpi));
             x < std::min(int(width), int(std::ceil((safe.x + area.x + area.width) * dpi))); ++x) {
            const auto* p = &pixels[(size_t(y) * width + x) * 4];
            if (p[3] > 240 && std::abs(int(p[0]) - int(ink >> 24)) < 55 &&
                std::abs(int(p[1]) - int((ink >> 16) & 255)) < 55 && std::abs(int(p[2]) - int((ink >> 8) & 255)) < 55) {
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
    }
    check(right >= left && std::abs((left + right + 1) / (2 * dpi) - (safe.x + area.x + area.width / 2)) <= 1.5,
          "2x2 title and detail are horizontally centered by visible pixels");
}

int verify(const std::filesystem::path& output, const std::shared_ptr<const cybercanvas::ImageData>& cover) {
    captionCases();
    int cases = 0;
    for (auto dimensions : {std::pair{1, 4}, std::pair{2, 2}, std::pair{2, 4}}) {
        const std::string id = "com.cyberdesktop.music.player." + std::to_string(dimensions.first) + "x" +
                               std::to_string(dimensions.second);
        const Spec spec{id.c_str(), Kind::Player, dimensions.first, dimensions.second};
        cdsdk::MockHost host;
        Canvas canvas;
        int action = 0;
        bind(canvas, host, spec, [&](uint32_t value) {
            action = int(value);
        });
        for (int theme = 0; theme < 3; ++theme) {
            for (int cell : {72, 80, 88}) {
                for (bool square : {false, true}) {
                    for (double dpi : {1., 1.25, 1.5, 2.}) {
                        const int lw = spec.columns * cell, lh = spec.rows * (square ? cell : cell * 5 / 4);
                        const unsigned w = unsigned(std::ceil(lw * dpi)), h = unsigned(std::ceil(lh * dpi));
                        std::vector<uint8_t> pixels(size_t(w) * h * 4);
                        const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), dpi};
                        const CdRect safe{6, 6, double(lw - 12), double(lh - 12)};
                        auto settings = palette(theme, spec.id);
                        const auto geometry = arrangeModernPlayer(spec, safe.width, safe.height);
                        check(std::abs(geometry.cover.width - geometry.cover.height) < .001,
                              "Record remains circular at every aspect ratio");
                        for (int state = 0; state < 6; ++state) {
                            canvas.cancelInput();
                            auto media = example(cover);
                            if (state == 1) {
                                media.recordDegrees = 90;
                                media.status = CD_MEDIA_PAUSED;
                            } else if (state == 2) {
                                media = {};
                            } else if (state == 3) {
                                media.title = L"这是一首很长很长的歌曲名称，用来核对文字边界 (DJ混音版)";
                                media.artist = L"很长的歌手信息与合作歌手名称";
                                media.album = L"很长很长的专辑名称，用来检查边界";
                            } else if (state == 4) {
                                media.commandResult = CD_ERROR_BUSY;
                                media.duration = 0;
                                media.cover = {};
                            } else if (state == 5) {
                                media.controls = 0;
                                const CdSettingValue toggles[]{
                                    {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_progress", 0},
                                    {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_background", 0}};
                                check(settings.apply(toggles, 2) == CD_OK,
                                      "Progress and background preferences retained");
                            }
                            const auto render = [&] {
                                check(canvas.render(spec, settings, {}, {}, {}, 1, {}, 0, frame, safe, media),
                                      "Actual grid, theme and DPI frame");
                            };
                            render();
                            for (unsigned y = 0; y < h; ++y) {
                                for (unsigned x = 0; x < w; ++x) {
                                    const auto* p = &pixels[(size_t(y) * w + x) * 4];
                                    check(p[0] <= p[3] && p[1] <= p[3] && p[2] <= p[3], "Premultiplied frame output");
                                    if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (lw - 6) * dpi ||
                                        y + .5 > (lh - 6) * dpi) {
                                        check(p[3] < 150, "Four sides retain six logical pixels");
                                    }
                                }
                            }
                            if (state == 0) {
                                const auto colors = cdsdk::widgetAppearance(settings);
                                if (spec.columns == 2) {
                                    centeredText(pixels, w, h, dpi, safe, geometry.title, colors.foreground);
                                    centeredText(pixels, w, h, dpi, safe, geometry.artist, colors.secondary);
                                }
                                const double radius = geometry.cover.width / 2;
                                const double cx = safe.x + geometry.cover.x + radius,
                                             cy = safe.y + geometry.cover.y + radius;
                                const auto px = unsigned((cx + radius * .89) * dpi),
                                           py = unsigned((cy - radius * .86) * dpi);
                                const auto* blank = &pixels[(size_t(py) * w + px) * 4];
                                check(std::abs(int(blank[0]) - int(colors.surface >> 24)) < 4 &&
                                          std::abs(int(blank[1]) - int((colors.surface >> 16) & 255)) < 4 &&
                                          std::abs(int(blank[2]) - int((colors.surface >> 8) & 255)) < 4,
                                      "The old tonearm pivot region contains only the panel surface");
                                const auto before = pixels;
                                media.recordDegrees = 47;
                                render();
                                check(before != pixels, "Cover rotates with the record");
                                for (unsigned y = 0; y < h; ++y) {
                                    for (unsigned x = 0; x < w; ++x) {
                                        if (std::hypot((x + .5) / dpi - cx, (y + .5) / dpi - cy) > radius + 1) {
                                            const auto offset = (size_t(y) * w + x) * 4;
                                            check(std::equal(pixels.begin() + offset, pixels.begin() + offset + 4,
                                                             before.begin() + offset),
                                                  "Rotation leaves all information and controls unchanged");
                                        }
                                    }
                                }
                                media.recordDegrees = 0;
                                render();
                                if (cell == 80 && dpi == 2 && !square) {
                                    const auto dir =
                                        output / (std::to_string(spec.columns) + "x" + std::to_string(spec.rows));
                                    std::filesystem::create_directories(dir);
                                    const auto name = theme == 0   ? L"preview-light.png"
                                                      : theme == 1 ? L"preview-dark.png"
                                                                   : L"preview-color.png";
                                    check(canvas.savePng((dir / name).wstring(), frame), "Native player preview saved");
                                }
                                for (int index = 0; index < 3; ++index) {
                                    const auto b = geometry.buttons[size_t(index)];
                                    check(b.x >= 0 && b.y >= 0 && b.x + b.width <= safe.width &&
                                              b.y + b.height <= safe.height,
                                          "Playback target fits its footprint");
                                    action = 0;
                                    CdInput input{sizeof(input),
                                                  CD_INPUT_PRESS,
                                                  CD_BUTTON_LEFT,
                                                  0,
                                                  safe.x + b.x + b.width / 2,
                                                  safe.y + b.y + b.height / 2,
                                                  0};
                                    canvas.input(input);
                                    input.kind = CD_INPUT_RELEASE;
                                    input.buttons = 0;
                                    canvas.input(input);
                                    check(action == index + 1, "Painted playback buttons dispatch the correct action");
                                }
                                check(
                                    playerHit(geometry, geometry.timeline.x + geometry.timeline.width / 2,
                                              geometry.timeline.y + geometry.timeline.height / 2, media.controls) == 4,
                                    "Seek target follows the painted progress bar");
                            } else if (state == 5) {
                                action = 0;
                                const auto b = geometry.buttons[1];
                                CdInput input{sizeof(input),
                                              CD_INPUT_PRESS,
                                              CD_BUTTON_LEFT,
                                              0,
                                              safe.x + b.x + b.width / 2,
                                              safe.y + b.y + b.height / 2,
                                              0};
                                canvas.input(input);
                                input.kind = CD_INPUT_RELEASE;
                                input.buttons = 0;
                                canvas.input(input);
                                check(action == 0, "Unavailable controls cannot dispatch commands");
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
    int qtArgc = 1;
    char name[] = "modern-player-design";
    char* qtArgv[]{name, nullptr};
    QApplication application(qtArgc, qtArgv);
    check(argc >= 2, "Fixed output directory required");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    cdsdk::Images images;
    images.set("cover", L"external/CyberDesktopSdkPlugins/plugins/widget-suite/tools/assets/album-lake.png", 0, 256);
    const auto deadline = GetTickCount64() + 5000;
    while (images.pending() && GetTickCount64() < deadline) {
        images.poll();
        Sleep(1);
    }
    const auto cover = images.get("cover").image;
    check(bool(cover), "Bounded sample cover loaded");
    const bool baseline = argc == 3 && std::wstring_view(argv[2]) == L"baseline";
    const int cases = baseline ? 0 : verify(output, cover);
    std::ofstream report(output / (baseline ? "baseline.txt" : "report.txt"));
    report << "cases=" << cases << '\n';
    std::cout << "PASS " << cases << " native player cases\n";
    for (auto dimensions : {std::pair{1, 4}, std::pair{2, 2}, std::pair{2, 4}}) {
        const std::string id = "com.cyberdesktop.music.player." + std::to_string(dimensions.first) + "x" +
                               std::to_string(dimensions.second);
        const Spec spec{id.c_str(), Kind::Player, dimensions.first, dimensions.second};
        const auto elapsed = benchmark(spec, cover);
        report << dimensions.second << "x" << dimensions.first << "RenderReadbackMs=" << elapsed << '\n';
        std::cout << dimensions.second << "x" << dimensions.first << ": " << elapsed << " ms/frame\n";
    }
    report << "gpuMeasured=false\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
