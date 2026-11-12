#include <CyberCanvas/Image.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/services/Icons.h>

#ifdef CD_TIMER_DESIGN_ICONS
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
#ifdef CD_TIMER_DESIGN_ICONS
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
#ifdef CD_TIMER_DESIGN_ICONS
    qputenv("QT_QPA_PLATFORM", "offscreen");
    int qtArgc = 1;
    char applicationName[] = "timer-design";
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
    const Spec spec{"com.cyberdesktop.timer.2x2", Kind::Timer, 2, 2};
    const std::array<const char*, 3> modes{"light", "dark", "color"};
    const std::array<const wchar_t*, 3> names{L"默认.亮", L"默认.暗", L"默认.彩"};
    std::array<Data, 4> states{};
    states[1].remaining = 18 * 60 + 42;
    states[1].running = true;
    states[2].remaining = 300;
    states[2].resting = true;
    states[3].remaining = 0;
    states[3].finished = true;
    const std::array<const wchar_t*, 4> captions{L"准备", L"运行", L"休息", L"完成"};
    std::array<std::array<std::shared_ptr<const cybercanvas::ImageData>, 4>, 3> images;
    std::ofstream timing(output / (baseline ? "cpu-before.csv" : "cpu-after.csv"));
    timing << "theme,state,cpu_wic_ms_per_frame\n";
    Renderer renderer;
#ifdef CD_TIMER_DESIGN_ICONS
    CdServiceHostApi host{};
    auto& base = *reinterpret_cast<CdHostApi*>(&host);
    base.struct_size = sizeof(host);
    base.abi_version = CD_PLUGIN_ABI_VERSION;
    host.query_service = queryService;
    const CdCreateContext context{sizeof(context), CD_PLUGIN_ABI_VERSION, spec.id, "preview", "", &base};
    renderer.bind(context, [](uint32_t) {
    });
#endif
    for (size_t column = 0; column < modes.size(); ++column) {
        const auto colors =
            column == 2 ? cdsdk::widgetFullColorPalette(spec.id) : cdsdk::widgetThemePalette(column == 1);
        auto settings = defaults(Kind::Timer);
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
        for (size_t row = 0; row < states.size(); ++row) {
            std::vector<uint8_t> pixels(size_t(320) * 400 * 4);
            CdFrame frame{sizeof(frame), 320, 400, 1280, pixels.size(), pixels.data(), 2};
            const CdRect safe{6, 6, 148, 188};
            if (!renderer.render(spec, settings, states[row], frame, safe)) {
                return 2;
            }
            const auto start = std::chrono::steady_clock::now();
            for (int repeat = 0; repeat < 40; ++repeat) {
                if (!renderer.render(spec, settings, states[row], frame, safe)) {
                    return 2;
                }
            }
            timing << modes[column] << ',' << row << ','
                   << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 40
                   << '\n';
            if (!baseline && row == 0) {
                const auto file = output / (std::string("timer-") + modes[column] + ".png");
                if (!renderer.savePng(file, frame)) {
                    return 3;
                }
                std::filesystem::copy_file(file, source / (std::string("preview-") + modes[column] + ".png"),
                                           std::filesystem::copy_options::overwrite_existing);
                if (column == 0) {
                    std::filesystem::copy_file(file, source / "preview.png",
                                               std::filesystem::copy_options::overwrite_existing);
                }
            }
            for (size_t pixel = 0; pixel < pixels.size(); pixel += 4) {
                std::swap(pixels[pixel], pixels[pixel + 2]);
            }
            images[column][row] = cybercanvas::ImageData::fromPremultipliedBgra(320, 400, std::move(pixels));
        }
    }
    constexpr uint32_t w = 760, h = 1030;
    std::vector<uint8_t> pixels(size_t(w) * h * 16);
    CdFrame frame{sizeof(frame), w * 2, h * 2, w * 8, pixels.size(), pixels.data(), 2};
    cdsdk::Canvas board;
    {
        auto painting = board.frame(frame);
        board.box(0, 0, w, h, 0, 0xDDE1E6FF);
        board.text(L"专注计时 · 原生主题与状态", 22, {20, 12, 720, 34}, 0x202226FF, false, true);
        board.text(L"2×2 格 · 160×200 px · 面板 148×188 px · 四边各 6px", 11, {20, 51, 720, 20}, 0x626A76FF, false);
        for (size_t column = 0; column < modes.size(); ++column) {
            const double x = 40 + double(column) * 240;
            board.text(names[column], 16, {x, 82, 220, 26}, 0x202226FF);
            for (size_t row = 0; row < states.size(); ++row) {
                const double y = 122 + double(row) * 225;
                board.text(captions[row], 10, {x, y - 15, 220, 16}, 0x626A76FF);
                board.image(*images[column][row], {x + 30, y, 160, 200});
            }
        }
        painting.finish();
    }
    if (!board.save((output / (baseline ? "timer-before.png" : "timer-themes.png")).wstring(), frame)) {
        return 4;
    }
    std::cout << "PASS timer theme/state previews and CPU WIC reference timings; no GPU utilization measured\n";
    return 0;
}
