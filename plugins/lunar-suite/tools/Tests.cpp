#include <CyberCanvas/DesktopWidgets.h>
#include <Windows.h>
#include <sdk/Appearance.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "plugins/lunar-suite/Lunar.h"
#include "plugins/lunar-suite/ModernLunar.h"

namespace {
void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

struct Host {
    CdTimerCallback callback = nullptr;
    void* user = nullptr;
    uint64_t token = 0, next = 1;
    int redraws = 0;

    static void CD_CALL redraw(void* p) {
        ++static_cast<Host*>(p)->redraws;
    }

    static CdResult CD_CALL timer(void* p, uint32_t interval, CdTimerCallback cb, void* u, uint64_t* token) {
        auto& h = *static_cast<Host*>(p);
        check(interval == 1000 && !h.token, "Unexpected calendar timer or duplicate subscription");
        h.callback = cb;
        h.user = u;
        *token = h.token = h.next++;
        return CD_OK;
    }

    static void CD_CALL stop(void* p, uint64_t token) {
        auto& h = *static_cast<Host*>(p);
        check(token == h.token, "Unknown timer");
        h.token = 0;
        h.callback = nullptr;
    }

    CdHostApi api{sizeof(api), CD_PLUGIN_ABI_VERSION, redraw, nullptr, nullptr, nullptr, stop, timer};
};

void applyPalette(cdsdk::Settings& settings, const cdsdk::WidgetAppearance& colors) {
    settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                     {"background_gradient_end", CD_SETTING_COLOR, colors.gradientEnd},
                     {"foreground", CD_SETTING_COLOR, colors.foreground},
                     {"secondary", CD_SETTING_COLOR, colors.secondary},
                     {"accent", CD_SETTING_COLOR, colors.accent}});
}

void centeredDay(const CdFrame& frame, CdRect safe, uint32_t accent) {
    const auto area = lunarplugin::modernLunarLayout({"test", 2, 2}, safe.width, safe.height).day;
    const auto dpi = frame.device_pixel_ratio;
    int left = int(frame.width), right = -1;
    for (int y = int((safe.y + area.y) * dpi); y < int((safe.y + area.y + area.height) * dpi); ++y) {
        for (int x = int((safe.x + area.x) * dpi); x < int((safe.x + area.x + area.width) * dpi); ++x) {
            const auto* pixel = frame.rgba + size_t(y) * frame.stride + size_t(x) * 4;
            if (pixel[3] == 255 && std::abs(int(pixel[0]) - int(accent >> 24)) < 3 &&
                std::abs(int(pixel[1]) - int((accent >> 16) & 255)) < 3 &&
                std::abs(int(pixel[2]) - int((accent >> 8) & 255)) < 3) {
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
    }
    check(right >= left, "Day number missing");
    check(std::abs((left + right + 1) / (2 * dpi) - (safe.x + area.x + area.width / 2)) < 1.5,
          "Day number ink not horizontally centered");
}

void navigation(lunarplugin::Spec spec) {
    if (spec.rows == 1) {
        return;
    }
    Host host;
    const CdCreateContext context{sizeof(context), CD_PLUGIN_ABI_VERSION, spec.id, "input", "", &host.api, &host};
    lunarplugin::Renderer renderer;
    uint32_t activated = 0;
    renderer.bind(context, [&](uint32_t id) {
        activated = id;
    });
    const CdRect safe{6, 6, double(spec.columns * 80 - 12), double(spec.rows * 100 - 12)};
    auto settings = lunarplugin::defaults();
    renderer.syncInput(spec, settings, {{2026, 11, 11}, {2026, 11, 11}, false}, safe);
    const auto layout = lunarplugin::modernLunarLayout(spec, safe.width, safe.height);
    const auto click = [&](cybercanvas::Rect bounds, uint32_t expected) {
        activated = 0;
        CdInput event{};
        event.struct_size = sizeof(event);
        event.x = safe.x + bounds.x + bounds.width / 2;
        event.y = safe.y + bounds.y + bounds.height / 2;
        event.buttons = CD_BUTTON_LEFT;
        event.kind = CD_INPUT_PRESS;
        renderer.input(event);
        event.kind = CD_INPUT_RELEASE;
        event.buttons = 0;
        renderer.input(event);
        if (activated != expected) {
            throw std::runtime_error("Navigation mismatch rows=" + std::to_string(spec.rows) +
                                     " expected=" + std::to_string(expected) + " actual=" + std::to_string(activated));
        }
    };
    click(layout.previous, 1);
    click(layout.next, 2);
    click(layout.header, 3);
    if (spec.rows >= 4) {
        click(layout.today, 4);
        const auto month = lunarplugin::monthGrid({2026, 11, 11}, true);
        const cybercanvas::CalendarGrid grid{layout.dates, size_t(month.rows)};
        click(grid.cell(10), 110);
    }
    renderer.syncInput(spec, settings, {{2026, 11, 11}, {1900, 1, 1}, false}, safe);
    click(layout.previous, 0);
}
}  // namespace

int main() {
    try {
        using namespace lunarplugin;
        check(!valid({1900, 2, 29}) && valid({2000, 2, 29}) && !valid({2101, 1, 1}), "Date validation");
        check(shiftMonth({2024, 1, 31}, 1) == Date{2024, 2, 29}, "Month end navigation");
        check(shiftMonth({1900, 1, 1}, -1) == Date{1900, 1, 1}, "Lower range navigation");
        check(weekday({2026, 2, 17}) == 2, "Weekday fixture");
        for (int day = 1; day <= 28; ++day) {
            const auto l = convert({2026, 2, day});
            check(l.month == (day < 17 ? 12 : 1) && l.day == (day < 17 ? day + 13 : day - 16),
                  "HKO February 2026 lunar fixture mismatch");
        }
        check(convert({2026, 2, 16}).festival == L"除夕", "Lunar New Year's Eve");
        check(convert({2026, 2, 17}).festival == L"春节", "Lunar New Year");
        check(convert({2026, 2, 4}).term == L"立春" && convert({2026, 2, 18}).term == L"雨水", "Solar term fixtures");
        check(convert({2026, 3, 3}).festival == L"元宵", "Lantern festival fixture");
        check(convert({2023, 3, 22}).leap && convert({2023, 3, 22}).month == 2, "Leap lunar month");
        const auto grid = monthGrid({2026, 2, 17}, true);
        check(grid.rows == 5 && grid.dates[0] == Date{2026, 1, 26} && grid.dates[22] == Date{2026, 2, 17},
              "Month layout fixture");
        check(monthGrid({2026, 2, 1}, false).dates[0] == Date{2026, 2, 1}, "Sunday start");
        auto settings = defaults();
        Renderer renderer;
        int count = 0;
        for (const auto spec : {Spec{"test", 1, 2}, Spec{"test", 2, 2}, Spec{"test", 4, 4}}) {
            for (double dpi : {1., 1.5, 2.}) {
                for (int cell : {72, 80, 88}) {
                    const int w = spec.columns * cell, h = spec.rows * cell * 5 / 4;
                    std::vector<uint8_t> pixels(size_t(w * dpi) * size_t(h * dpi) * 4);
                    CdFrame frame{sizeof(frame),
                                  uint32_t(w * dpi),
                                  uint32_t(h * dpi),
                                  uint32_t(w * dpi) * 4,
                                  pixels.size(),
                                  pixels.data(),
                                  dpi};
                    for (int mode : {0, 1, 2}) {
                        const auto colors = mode == 2 ? cdsdk::widgetFullColorPalette("calendar.lunar.4x4")
                                                      : cdsdk::widgetThemePalette(mode == 1);
                        applyPalette(settings, colors);
                        const CdRect safe{6, 6, double(w - 12), double(h - 12)};
                        for (int background : {0, 1}) {
                            const CdSettingValue option{sizeof(option), CD_SETTING_TOGGLE, "show_background",
                                                        background};
                            check(settings.apply(&option, 1) == CD_OK, "Background setting");
                            check(renderer.render(spec, settings, {{2026, 11, 11}, {2026, 11, 11}, mode == 1}, frame,
                                                  safe),
                                  "DPI render");
                            size_t alpha = 0;
                            for (size_t i = 3; i < pixels.size(); i += 4) {
                                alpha += pixels[i] != 0;
                                check(pixels[i - 1] <= pixels[i] && pixels[i - 2] <= pixels[i] &&
                                          pixels[i - 3] <= pixels[i],
                                      "Nonpremultiplied output");
                            }
                            check(alpha > 20, "Empty calendar");
                            for (uint32_t y = 0; y < frame.height; ++y) {
                                for (uint32_t x = 0; x < frame.width; ++x) {
                                    if (x < 6 * dpi || y < 6 * dpi || x >= frame.width - 6 * dpi ||
                                        y >= frame.height - 6 * dpi) {
                                        const auto* pixel = pixels.data() + size_t(y) * frame.stride + x * 4;
                                        check(pixel[3] <= 90 && pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0,
                                              "Only faint neutral shadow may enter six-pixel outer margin");
                                    }
                                }
                            }
                            if (background) {
                                check(pixels[size_t(frame.height / 2) * frame.stride + size_t(6 * dpi) * 4 + 3] > 200,
                                      "Panel edge is farther than six logical pixels");
                            }
                            if (spec.rows == 2) {
                                centeredDay(frame, safe, colors.accent);
                            }
                            const auto before = pixels;
                            check(renderer.render(spec, settings, {{2026, 11, 11}, {2026, 11, 11}, mode == 1}, frame,
                                                  safe) &&
                                      pixels == before,
                                  "Identical calendar frame changed");
                            ++count;
                        }
                    }
                }
            }
            navigation(spec);
            Host host;
            CdCreateContext c{sizeof(c), CD_PLUGIN_ABI_VERSION, spec.id, "test", "", &host.api, &host};
            CdInstanceApi instance{};
            check(create(spec, &c, &instance, sizeof(instance)) == CD_OK && host.token, "Create and subscribe");
            const int redraws = host.redraws;
            host.callback(host.user, 1000);
            check(host.redraws == redraws, "Unchanged day repainted");
            const CdSettingValue invalid{sizeof(invalid), CD_SETTING_CHOICE, "lighting", 0, 0, "bad"};
            check(instance.apply_settings(instance.instance, &invalid, 1) == CD_ERROR_ARGUMENT,
                  "Invalid setting accepted");
            uint8_t state[8]{};
            uint64_t size = 0;
            check(instance.save_state(instance.instance, state, 8, &size) == CD_OK && size == 8, "Save selected date");
            state[5] = 13;
            check(instance.restore_state(instance.instance, state, 8) == CD_ERROR_ARGUMENT, "Invalid state accepted");
            instance.set_paused(instance.instance, 1);
            check(!host.token, "Hidden timer retained");
            instance.set_paused(instance.instance, 0);
            check(host.token, "Resume timer missing");
            instance.destroy(instance.instance);
            check(!host.token, "Timer leaked after destroy");
        }
        std::cout << "PASS: lunar fixtures, leap month, festivals, terms, month navigation, " << count
                  << " DPI/theme/background renders, state validation and lifecycle\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
