#include <Windows.h>
#include <sdk/Appearance.h>
#include <sdk/Images.h>
#include <sdk/services/Keyboard.h>
#include <sdk/tools/Runtime.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/widget-suite/ModernAlbum.h"
#include "plugins/widget-suite/Widget.h"

namespace {
void check(bool value, const char* text) {
    if (!value) {
        throw std::runtime_error(text);
    }
}

cdsdk::Settings palette(int theme) {
    auto settings = widgetplugin::defaults(widgetplugin::Kind::Album);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.album.2x4")
                                   : cdsdk::widgetThemePalette(theme == 1);
    const CdSettingValue values[]{{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", colors.surface},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", colors.foreground},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", colors.secondary},
                                  {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", colors.accent}};
    check(settings.apply(values, uint32_t(std::size(values))) == CD_OK, "apply album theme");
    return settings;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    using namespace widgetplugin;
    if (argc != 3) {
        return 2;
    }
    const std::filesystem::path output(argv[1]), sample(argv[2]);
    std::filesystem::create_directories(output);
    cdsdk::Images images;
    images.set("lake", sample, 0, 704);
    const auto deadline = GetTickCount64() + 10000;
    while (images.pending() && GetTickCount64() < deadline) {
        images.poll();
        Sleep(1);
    }
    const auto source = images.get("lake").image;
    check(bool(source), "load bounded album sample photograph");
    const Spec spec{"com.cyberdesktop.album.2x4", Kind::Album, 2, 4};
    nlohmann::json cases = nlohmann::json::array();
    for (int theme = 0; theme < 3; ++theme) {
        auto settings = palette(theme);
        for (int cell : {72, 80, 88}) {
            for (double dpi : {1., 1.25, 2.}) {
                cdsdk::MockHost host;
                host.backgroundServicesEnabled = false;
                Canvas canvas;
                const CdCreateContext context{sizeof(context), 1, spec.id, "album-design", "", &host.api, &host};
                int action = 0;
                canvas.bind(context, [&](uint32_t id) {
                    action = int(id);
                });
                Photo photo{source, 11, 48};
                photo.filename = L"湖畔清晨";
                const int logicalWidth = cell * 4, logicalHeight = cell * 5 / 2;
                const auto width = uint32_t(std::ceil(logicalWidth * dpi));
                const auto height = uint32_t(std::ceil(logicalHeight * dpi));
                std::vector<uint8_t> pixels(size_t(width) * height * 4);
                const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                const CdRect safe{6, 6, double(logicalWidth - 12), double(logicalHeight - 12)};
                const auto layout = arrangeModernAlbum(safe.width, safe.height, 10);
                const auto render = [&](const Photo& current, AlbumPlayback playback = {}) {
                    check(canvas.render(spec, settings, {}, current, {}, 1, {}, 0, frame, safe, {}, 0, {}, nullptr,
                                        playback),
                          "render default album at actual DPI");
                };
                render(photo);
                const auto normal = pixels;
                for (uint32_t y = 0; y < height; ++y) {
                    for (uint32_t x = 0; x < width; ++x) {
                        if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (logicalWidth - 6) * dpi ||
                            y + .5 > (logicalHeight - 6) * dpi) {
                            check(pixels[(size_t(y) * width + x) * 4 + 3] < 150,
                                  "each side retains six pixels without a solid body or hard shadow");
                        }
                    }
                }
                if (cell == 80 && dpi == 2) {
                    const auto name = theme == 0   ? L"preview-light.png"
                                      : theme == 1 ? L"preview-dark.png"
                                                   : L"preview-color.png";
                    check(canvas.savePng((output / name).wstring(), frame),
                          "write real-rendered album catalog preview");
                    if (theme == 0) {
                        check(canvas.savePng((output / L"preview.png").wstring(), frame),
                              "write standard catalog preview");
                    }
                }
                CdInput pointer{};
                pointer.struct_size = sizeof(pointer);
                pointer.kind = CD_INPUT_MOVE;
                pointer.x = safe.x + safe.width / 2;
                pointer.y = safe.y + safe.height / 2;
                canvas.input(pointer);
                render(photo);
                check(pixels != normal, "hover displays the album playback toolbar");
                if (cell == 80 && dpi == 2) {
                    check(canvas.savePng((output / (L"hover-" + std::to_wstring(theme) + L".png")).wstring(), frame),
                          "write hover view");
                }
                const auto click = [&](cybercanvas::Rect r) {
                    pointer.x = safe.x + r.x + r.width / 2;
                    pointer.y = safe.y + r.y + r.height / 2;
                    pointer.buttons = CD_BUTTON_LEFT;
                    pointer.kind = CD_INPUT_PRESS;
                    canvas.input(pointer);
                    pointer.kind = CD_INPUT_RELEASE;
                    pointer.buttons = 0;
                    canvas.input(pointer);
                };
                for (int index = 0; index < 3; ++index) {
                    action = 0;
                    click(layout.buttons[size_t(index)]);
                    check(action == index + 1, "hover buttons use the exact drawn hit regions");
                }
                check(!modernAlbumPhotoHit(layout, layout.counter.x + 2, layout.counter.y + 2, true) &&
                          !modernAlbumPhotoHit(layout, layout.buttons[0].x + 2, layout.buttons[0].y + 2, false),
                      "counter and toolbar double-clicks never navigate the photograph");
                render(photo, {false, true});
                action = 0;
                click(layout.buttons[2]);
                check(action == 0, "pending image navigation cannot be repeated");
                photo.count = 1;
                render(photo);
                action = 0;
                click(layout.buttons[0]);
                check(action == 0, "a single photograph disables navigation");
                photo.count = 48;
                pointer.kind = CD_INPUT_LEAVE;
                pointer.buttons = 0;
                canvas.input(pointer);
                render(photo);
                check(pixels == normal, "leaving hides controls and restores the exact normal state");
                action = 0;
                host.uiFocus(true);
                check(host.uiKey(CD_KEY_TAB), "keyboard focus enters the hidden album toolbar");
                render(photo);
                check(pixels != normal, "keyboard focus reveals the same toolbar");
                check(host.uiKey(CD_KEY_ENTER) && action == 1, "keyboard activates the focused photo control");
                host.uiFocus(false);
                canvas.cancelInput();
                render(photo);
                const auto begin = std::chrono::steady_clock::now();
                for (int index = 0; index < 20; ++index) {
                    render(photo);
                }
                const auto ns =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - begin)
                        .count();
                render({});
                if (cell == 80 && dpi == 2) {
                    check(canvas.savePng((output / (L"empty-" + std::to_wstring(theme) + L".png")).wstring(), frame),
                          "write empty album view");
                }
                check(std::none_of(host.subscriptions.cbegin(), host.subscriptions.cend(),
                                   [](const auto& item) {
                                       return item.second.timer != nullptr && item.second.interval != 3.;
                                   }),
                      "album view adds no polling or animation timers beyond SDK idle cache retirement");
                cases.push_back({{"theme", theme},
                                 {"cell", cell},
                                 {"dpi", dpi},
                                 {"warmCpuFrameNs", ns / 20},
                                 {"frameBytes", pixels.size()}});
            }
        }
    }
    std::ofstream(output / "report.json")
        << nlohmann::json{{"passed", true}, {"cases", cases}, {"gpuMeasured", false}}.dump(2);
    std::cout
        << "PASS: 27 album layouts; three themes, hover, pointer controls, pending navigation and six-pixel margins\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
