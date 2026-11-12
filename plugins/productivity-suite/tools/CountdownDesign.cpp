#include <CyberCanvas/Image.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/services/Icons.h>

#ifdef CD_COUNTDOWN_DESIGN_ICONS
#include <CyberGlass/Icons.h>

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <cstring>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "plugins/productivity-suite/Productivity.h"

namespace {
#ifdef CD_COUNTDOWN_DESIGN_ICONS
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

CdResult CD_CALL queryService(void*, const char* name, uint32_t version, void* output, uint32_t capacity) {
    if (std::strcmp(name, CD_SERVICE_ICONS) || version != 1 || capacity < sizeof(CdIconsApi)) {
        return CD_ERROR_UNSUPPORTED;
    }
    *static_cast<CdIconsApi*>(output) = {sizeof(CdIconsApi), 1, rasterIcon};
    return CD_OK;
}
#endif
}  // namespace

int wmain(int argc, wchar_t** argv) {
#ifdef CD_COUNTDOWN_DESIGN_ICONS
    qputenv("QT_QPA_PLATFORM", "offscreen");
    int qtArgc = 1;
    char applicationName[] = "countdown-design";
    char* qtArgv[]{applicationName, nullptr};
    QApplication application(qtArgc, qtArgv);
#endif
    if (argc != 4) {
        return 1;
    }
    using namespace productivity;
    const std::filesystem::path output(argv[1]), source(argv[2]);
    const bool baseline = std::wstring(argv[3]) == L"baseline";
    std::filesystem::create_directories(output);
    const std::array<Spec, 2> specs{Spec{"com.cyberdesktop.countdown.1x4", Kind::Countdown, 1, 4},
                                    Spec{"com.cyberdesktop.countdown.1x2", Kind::Countdown, 1, 2}};
    const std::array<const char*, 2> folders{"countdown-1x4", "countdown-1x2"};
    const std::array<const char*, 3> modes{"light", "dark", "color"};
    const std::array<const wchar_t*, 3> names{L"默认.亮", L"默认.暗", L"默认.彩"};
    std::array<std::array<std::shared_ptr<const cybercanvas::ImageData>, 2>, 3> images;
    std::ofstream timing(output / (baseline ? "cpu-before.csv" : "cpu-after.csv"));
    timing << "size,theme,cpu_wic_ms_per_frame\n";
    Renderer renderer;
#ifdef CD_COUNTDOWN_DESIGN_ICONS
    CdServiceHostApi host{};
    auto& base = *reinterpret_cast<CdHostApi*>(&host);
    base.struct_size = sizeof(host);
    base.abi_version = CD_PLUGIN_ABI_VERSION;
    host.query_service = queryService;
    const CdCreateContext context{sizeof(context), CD_PLUGIN_ABI_VERSION, "countdown-design", "preview", "", &base};
    renderer.bind(context, [](uint32_t) {
    });
#endif
    for (size_t column = 0; column < modes.size(); ++column) {
        for (size_t row = 0; row < specs.size(); ++row) {
            const auto spec = specs[row];
            const auto colors =
                column == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(column == 1);
            auto settings = defaults(Kind::Countdown);
            settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                             {"background_fill",
                              CD_SETTING_CHOICE,
                              0,
                              0,
                              colors.gradient ? "linear" : "solid",
                              0,
                              0,
                              {"solid", "linear"}},
                             {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd},
                             {"foreground", CD_SETTING_COLOR, colors.foreground},
                             {"secondary", CD_SETTING_COLOR, colors.secondary},
                             {"accent", CD_SETTING_COLOR, colors.accent},
                             {"background_corner_radius", CD_SETTING_INTEGER, 14, 0, "", 0, 32}});
            Data data;
            data.days = 51;
            const uint32_t w = spec.columns * 80, h = 100;
            std::vector<uint8_t> pixels(size_t(w) * h * 16);
            CdFrame frame{sizeof(frame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
            const CdRect safe{6, 6, double(w - 12), double(h - 12)};
            if (!renderer.render(spec, settings, data, frame, safe)) {
                return 2;
            }
            const auto start = std::chrono::steady_clock::now();
            for (int repeat = 0; repeat < 40; ++repeat) {
                if (!renderer.render(spec, settings, data, frame, safe)) {
                    return 2;
                }
            }
            timing << folders[row] << ',' << modes[column] << ','
                   << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 40
                   << '\n';
            if (!baseline) {
                const auto file = output / (std::string(folders[row]) + "-" + modes[column] + ".png");
                if (!renderer.savePng(file, frame)) {
                    return 3;
                }
                const auto folder = source / folders[row];
                std::filesystem::copy_file(file, folder / (std::string("preview-") + modes[column] + ".png"),
                                           std::filesystem::copy_options::overwrite_existing);
                if (column == 0) {
                    std::filesystem::copy_file(file, folder / "preview.png",
                                               std::filesystem::copy_options::overwrite_existing);
                }
            }
            for (size_t pixel = 0; pixel < pixels.size(); pixel += 4) {
                std::swap(pixels[pixel], pixels[pixel + 2]);
            }
            images[column][row] = cybercanvas::ImageData::fromPremultipliedBgra(w * 2, h * 2, std::move(pixels));
        }
    }
    constexpr uint32_t w = 1120, h = 440;
    std::vector<uint8_t> pixels(size_t(w) * h * 16);
    CdFrame frame{sizeof(frame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
    cdsdk::Canvas board;
    {
        auto painting = board.frame(frame);
        board.box(0, 0, w, h, 0, 0xDDE1E6FF);
        board.text(L"倒数日 · 原生三主题", 23, {24, 12, 1072, 34}, 0x202226FF, false, true);
        board.text(L"真实占格 4×1 / 2×1 · 同一缩放 · 面板四边各 6px", 12, {24, 55, 1072, 22}, 0x626A76FF, false);
        for (size_t column = 0; column < modes.size(); ++column) {
            const double x = 20 + double(column) * 360;
            board.text(names[column], 17, {x, 86, 360, 28}, 0x202226FF);
            board.text(L"4×1 · 320×100", 11, {x, 119, 360, 18}, 0x626A76FF);
            board.image(*images[column][0], {x + 20, 144, 320, 100});
            board.text(L"2×1 · 160×100", 11, {x, 265, 360, 18}, 0x626A76FF);
            board.image(*images[column][1], {x + 100, 290, 160, 100});
        }
        painting.finish();
    }
    if (!board.save((output / (baseline ? "countdown-before.png" : "countdown-themes.png")).wstring(), frame)) {
        return 4;
    }
    std::cout << "PASS six countdown previews; CPU WIC timings exported, no GPU utilization measured\n";
    return 0;
}
