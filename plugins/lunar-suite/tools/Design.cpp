#include <CyberCanvas/Image.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/services/Icons.h>

#ifdef CD_LUNAR_DESIGN_ICONS
#include <CyberGlass/Icons.h>

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <cstring>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "plugins/lunar-suite/Lunar.h"

namespace {
#ifdef CD_LUNAR_DESIGN_ICONS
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

void palette(cdsdk::Settings& settings, const cdsdk::WidgetAppearance& colors) {
    settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                     {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd},
                     {"foreground", CD_SETTING_COLOR, colors.foreground},
                     {"secondary", CD_SETTING_COLOR, colors.secondary},
                     {"accent", CD_SETTING_COLOR, colors.accent}});
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
#ifdef CD_LUNAR_DESIGN_ICONS
    qputenv("QT_QPA_PLATFORM", "offscreen");
    int qtArgc = 1;
    char applicationName[] = "lunar-design";
    char* qtArgv[]{applicationName, nullptr};
    QApplication application(qtArgc, qtArgv);
#endif
    if (argc != 3) {
        return 1;
    }
    using namespace lunarplugin;
    const std::filesystem::path output(argv[1]), source(argv[2]);
    std::filesystem::create_directories(output);
    const std::array<Spec, 3> specs{Spec{"1x2", 1, 2}, Spec{"2x2", 2, 2}, Spec{"4x4", 4, 4}};
    const std::array<const char*, 3> modes{"light", "dark", "color"};
    const std::array<const wchar_t*, 3> names{L"默认.亮", L"默认.暗", L"默认.彩"};
    std::array<std::array<std::shared_ptr<const cybercanvas::ImageData>, 3>, 3> images;
    std::ofstream timing(output / "cpu-render.csv");
    timing << "size,theme,cpu_wic_ms_per_frame\n";
    Renderer renderer;
#ifdef CD_LUNAR_DESIGN_ICONS
    CdServiceHostApi host{};
    auto& base = *reinterpret_cast<CdHostApi*>(&host);
    base.struct_size = sizeof(host);
    base.abi_version = CD_PLUGIN_ABI_VERSION;
    host.query_service = queryService;
    const CdCreateContext context{sizeof(context), CD_PLUGIN_ABI_VERSION, "lunar-design", "preview", "", &base};
    renderer.bind(context, [](uint32_t) {
    });
#endif
    for (size_t column = 0; column < modes.size(); ++column) {
        const auto colors = column == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.calendar.lunar.4x4")
                                        : cdsdk::widgetThemePalette(column == 1);
        for (size_t row = 0; row < specs.size(); ++row) {
            const auto spec = specs[row];
            auto settings = defaults();
            palette(settings, colors);
            const uint32_t w = spec.columns * 80, h = spec.rows * 100;
            std::vector<uint8_t> pixels(size_t(w * h) * 16);
            CdFrame frame{sizeof(frame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
            const auto name = std::string(spec.id) + "-" + modes[column] + ".png";
            const CdRect safe{6, 6, double(w - 12), double(h - 12)};
            const View view{{2026, 11, 11}, {2026, 11, 11}, column == 1};
            if (!renderer.render(spec, settings, view, frame, safe) ||
                !renderer.save((output / name).wstring(), frame)) {
                return 2;
            }
            const auto start = std::chrono::steady_clock::now();
            for (int repeat = 0; repeat < 30; ++repeat) {
                if (!renderer.render(spec, settings, view, frame, safe)) {
                    return 2;
                }
            }
            timing << spec.id << ',' << modes[column] << ','
                   << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 30
                   << '\n';
            const auto folder = source / "packages" / spec.id;
            std::filesystem::copy_file(output / name, folder / (std::string("preview-") + modes[column] + ".png"),
                                       std::filesystem::copy_options::overwrite_existing);
            if (column == 0) {
                std::filesystem::copy_file(output / name, folder / "preview.png",
                                           std::filesystem::copy_options::overwrite_existing);
            }
            for (size_t pixel = 0; pixel < pixels.size(); pixel += 4) {
                std::swap(pixels[pixel], pixels[pixel + 2]);
            }
            images[column][row] = cybercanvas::ImageData::fromPremultipliedBgra(w * 2, h * 2, std::move(pixels));
        }
    }
    constexpr uint32_t boardWidth = 1120, boardHeight = 938;
    std::vector<uint8_t> pixels(size_t(boardWidth) * boardHeight * 16);
    CdFrame frame{sizeof(frame), boardWidth * 2, boardHeight * 2, boardWidth * 8, pixels.size(), pixels.data(), 2};
    cdsdk::Canvas board;
    {
        auto painting = board.frame(frame);
        board.box(0, 0, boardWidth, boardHeight, 0, 0xDEE2E7FF);
        board.text(L"纸笺农历 · 三种主题", 23, {24, 12, 1072, 38}, 0x202226FF, false, true);
        board.text(L"紧凑网格 80×100 px · 四边各留白 6px · 原生渲染预览", 12, {24, 53, 1072, 22}, 0x626A76FF, false);
        for (size_t column = 0; column < modes.size(); ++column) {
            const double x = 20 + double(column) * 360;
            board.text(names[column], 17, {x, 84, 360, 28}, 0x202226FF, true, true);
            board.image(*images[column][0], {x + 100, 132, 160, 100});
            board.text(L"2×1", 11, {x, 113, 360, 18}, 0x626A76FF);
            board.image(*images[column][1], {x + 100, 262, 160, 200});
            board.text(L"2×2", 11, {x, 242, 360, 18}, 0x626A76FF);
            board.image(*images[column][2], {x + 20, 502, 320, 400});
            board.text(L"4×4", 11, {x, 478, 360, 20}, 0x626A76FF);
        }
        painting.finish();
    }
    if (!board.save((output / "lunar-themes.png").wstring(), frame)) {
        return 3;
    }
    std::cout
        << "PASS nine native previews and three-theme board; CPU WIC timings exported, no GPU utilization measured\n";
    return 0;
}
