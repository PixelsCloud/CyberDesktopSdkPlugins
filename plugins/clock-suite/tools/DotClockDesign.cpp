#include <CyberCanvas/Canvas.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/clock-suite/Clock.h"
#include "plugins/clock-suite/DotClock.h"
#include "sdk/Canvas.h"
#include "sdk/Environment.h"
#include "tools/Runtime.h"

namespace {
void check(bool success, const char* message) {
    if (!success) {
        throw std::runtime_error(message);
    }
}

CdColor color(uint32_t value) {
    return {uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)};
}

void checkMargins(const CdFrame& frame) {
    const double margin = 6 * frame.device_pixel_ratio;
    for (uint32_t y = 0; y < frame.height; ++y) {
        for (uint32_t x = 0; x < frame.width; ++x) {
            if (x < margin - 1 || y < margin - 1 || x >= frame.width - margin + 1 || y >= frame.height - margin + 1) {
                check(frame.rgba[size_t(y) * frame.stride + x * 4 + 3] < 160, "all four outer margins remain clear");
            }
        }
    }
}

void checkClockInk(const std::vector<uint8_t>& expected, const std::vector<uint8_t>& actual, CdColor accent) {
    size_t cores = 0;
    const auto ink = [&](const uint8_t* pixel) {
        return std::abs(int(pixel[0]) - accent.r) <= 2 && std::abs(int(pixel[1]) - accent.g) <= 2 &&
               std::abs(int(pixel[2]) - accent.b) <= 2;
    };
    for (int y = 7; y < 93; ++y) {
        for (int x = 7; x < 313; ++x) {
            const auto offset = (size_t(y) * 320 + x) * 4;
            if (x < 256) {
                check(std::equal(expected.begin() + offset, expected.begin() + offset + 4, actual.begin() + offset),
                      "particle animation does not alter the live hour or minute");
                continue;
            }
            const auto* pixel = expected.data() + offset;
            bool flat = true;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto* neighbor = expected.data() + (size_t(y + dy) * 320 + x + dx) * 4;
                    flat &= std::equal(pixel, pixel + 4, neighbor);
                }
            }
            if (flat) {
                check(ink(pixel) == ink(actual.data() + offset),
                      "live second digit cores match while particles accumulate");
                cores += ink(pixel);
            }
        }
    }
    check(cores > 15, "compare visible second digit interiors rather than particle pixels");
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    using namespace clockplugin;
    if (argc != 2) {
        return 2;
    }
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    const Spec wide{"com.cyberdesktop.clock.pixelround.1x4", false, 1, 4, false, Display::PixelRound};
    auto appearance = options(defaults(wide), {});
    Time time{2026, 11, 11, 3, 23, 41, 30, 0};
    DotClock motion;
    check(!motion.update(time, appearance, 1000, true), "first frame is still");
    std::vector<uint8_t> motionPixels(320 * 100 * 4);
    const CdFrame motionFrame{sizeof(motionFrame), 320, 100, 1280, motionPixels.size(), motionPixels.data(), 1};
    cdsdk::Canvas motionCanvas;
    {
        auto painting = motionCanvas.frame(motionFrame);
        motion.draw(motionCanvas, L"23:41:30", {6, 6, 296, 76}, appearance, true, true);
    }
    ++time.second;
    check(motion.update(time, appearance, 2000, true), "changed seconds start physics");
    check(motion.particles().size() >= 8 && motion.particles().size() <= 15,
          "random 8 to 15 particle burst starts above the two second rigid bodies");
    const auto firstBurst = motion.particles().size();
    bool fell = false, bounced = false, movedDigit = false;
    std::array<DotParticle, 15> previousParticles{};
    std::copy(motion.particles().begin(), motion.particles().end(), previousParticles.begin());
    for (int elapsed = 8; elapsed < 420; elapsed += 8) {
        check(motion.update(time, appearance, 2000 + elapsed, true), "advance short particle effect");
        movedDigit |= std::abs(motion.secondsOffset(1)) > .01;
        for (size_t index = 0; index < motion.particles().size(); ++index) {
            const auto particle = motion.particles()[index];
            fell |= particle.y > previousParticles[index].y + .005;
            bounced |= particle.y < previousParticles[index].y - .005;
            previousParticles[index] = particle;
        }
        if (elapsed >= 184) {
            check(motion.secondsOffset(0) == 0 && motion.secondsOffset(1) == 0,
                  "second digits settle within 180 ms while particles continue");
        }
    }
    check(fell && bounced && movedDigit, "Box2D particles hit digit shapes and rebound; seconds retain a short bounce");
    for (int elapsed = 420; elapsed < 1000; elapsed += 8) {
        check(motion.update(time, appearance, 2000 + elapsed, true) && motion.particles().size() == firstBurst,
              "particles remain alive long enough to accumulate");
        for (const auto& particle : motion.particles()) {
            check(particle.y < 8.5, "invisible bottom rigid body prevents particles falling through");
        }
    }
    ++time.second;
    check(motion.update(time, appearance, 3000, true), "emit a second batch without removing the first");
    const auto secondBurst = motion.particles().size() - firstBurst;
    check(secondBurst >= 8 && secondBurst <= 15, "two random particle batches coexist");
    for (uint64_t now = 3008; now <= 4992; now += 8) {
        check(motion.update(time, appearance, now, true), "continue stacking until each batch reaches its own expiry");
        for (const auto& particle : motion.particles()) {
            check(particle.y < 8.5, "stacked particles stay above the invisible floor");
        }
        if (now == 4000) {
            check(motion.particles().size() == secondBurst, "only the two-second-old batch expires");
        }
    }
    check(!motion.update(time, appearance, 5000, true) && motion.particles().empty(),
          "particles expire two seconds after birth and release the animation timer");
    ++time.second;
    check(!motion.update(time, appearance, 6000, false), "disabled motion remains still");
    motion.reset();
    check(!motion.update(time, appearance, 7000, true), "resume does not replay missed ticks");

    cdsdk::NativeInstance native;
    auto& host = native.host;
    host.backgroundServicesEnabled = false;
    host.fixedUnixMs = 1794411690000;
    const CdCreateContext context{sizeof(context), 1, wide.id, "dot-clock-design", "", &host.api, &host};
    auto& instance = native.api;
    check(create(wide, &context, &instance, sizeof(instance)) == CD_OK, "create real dot clock controller");
    std::vector<uint8_t> pixels(320 * 100 * 4);
    const CdFrame frame{sizeof(frame), 320, 100, 1280, pixels.size(), pixels.data(), 1};
    CdLayout layout{};
    layout.struct_size = sizeof(layout);
    layout.logical_width = 320;
    layout.logical_height = 100;
    layout.device_pixel_ratio = 1;
    layout.safe_content = {6, 6, 308, 88};
    instance.layout_changed(instance.instance, &layout);
    check(instance.render(instance.instance, &frame) == CD_OK, "render initial controller frame");
    const auto fastTimers = [&] {
        return std::count_if(host.subscriptions.begin(), host.subscriptions.end(), [](const auto& entry) {
            return entry.second.timer && entry.second.interval < .1;
        });
    };
    check(fastTimers() == 0, "idle controller has no fast timer");
    const auto slowTimer = [&]() -> uint64_t {
        for (const auto& [token, subscription] : host.subscriptions) {
            if (subscription.timer && subscription.interval == 1) {
                return token;
            }
        }
        return 0;
    }();
    host.virtualTime = 1;
    *host.fixedUnixMs += 1000;
    check(instance.render(instance.instance, &frame) == CD_OK && fastTimers() == 1, "tick enables one temporary timer");
    check(slowTimer && host.subscriptions.contains(slowTimer), "animation retains the original one-second clock timer");
    for (int index = 1; index <= 135; ++index) {
        host.tick(1 + index / 60.);
        check(instance.render(instance.instance, &frame) == CD_OK, "render bounded animation frame");
    }
    check(fastTimers() == 0, "settled clock returns to its slow timer");
    check(host.subscriptions.contains(slowTimer), "finishing animation cannot postpone the next second tick");
    const auto settled = pixels;
    const CdSettingValue disabled{sizeof(disabled), CD_SETTING_TOGGLE, "dot_physics", 0};
    check(instance.apply_settings(instance.instance, &disabled, 1) == CD_OK &&
              instance.render(instance.instance, &frame) == CD_OK && settled == pixels,
          "settled frame is pixel-identical to motion disabled");
    instance.set_paused(instance.instance, 1);
    check(fastTimers() == 0, "hidden clocks release animation timers");
    instance.destroy(instance.instance);
    instance = {};
    check(host.subscriptions.empty(), "destroy releases callbacks and timers");

    for (const int phase : {0, 470, 930}) {
        cdsdk::NativeInstance clock;
        auto& clockHost = clock.host;
        clockHost.backgroundServicesEnabled = false;
        const uint64_t start = 1794411690000 + phase;
        clockHost.fixedUnixMs = start;
        const CdCreateContext clockContext{sizeof(clockContext), 1,         wide.id, "seconds-cadence", "",
                                           &clockHost.api,       &clockHost};
        check(create(wide, &clockContext, &clock.api, sizeof(clock.api)) == CD_OK, "create cadence fixture");
        clock.api.layout_changed(clock.api.instance, &layout);
        check(clock.api.render(clock.api.instance, &frame) == CD_OK, "start cadence fixture");
        cdsdk::Environment environment;
        environment.bind(clockContext);
        Renderer reference;
        std::vector<uint8_t> expected(pixels.size());
        auto expectedFrame = frame;
        expectedFrame.rgba = expected.data();
        int observed = 0;
        for (int milliseconds = 8; milliseconds <= 18000; milliseconds += 8) {
            clockHost.fixedUnixMs = start + milliseconds;
            clockHost.tick(milliseconds / 1000.);
            if (clockHost.dirty.exchange(false)) {
                check(clock.api.render(clock.api.instance, &frame) == CD_OK, "render only host-requested clock frames");
            }
            const auto fraction = (start + milliseconds) % 1000;
            if (fraction >= 800 && fraction < 808) {
                const auto local = cdsdk::Environment::localTime(environment.snapshot());
                const Time current{local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_wday,
                                   local.tm_hour,        local.tm_min,     local.tm_sec,  0};
                check(reference.render(wide, appearance, current, expectedFrame, {6, 6, 308, 88}),
                      "render independent live-time reference");
                checkClockInk(expected, pixels, appearance.accent);
                ++observed;
            }
        }
        check(observed == 18, "18 consecutive seconds retain cadence with non-aligned startup times");
        *clockHost.fixedUnixMs += 1000;
        clockHost.virtualTime += 1;
        check(clock.api.render(clock.api.instance, &frame) == CD_OK, "restart effect before hiding");
        clock.api.set_paused(clock.api.instance, 1);
        check(std::none_of(clockHost.subscriptions.begin(), clockHost.subscriptions.end(),
                           [](const auto& entry) {
                               return entry.second.timer && entry.second.interval < .1;
                           }),
              "hiding during an effect immediately releases its animation timer");
    }

    Renderer renderer;
    int cases = 0;
    double staticNs = 0, activeNs = 0;
    for (const bool round : {false, true}) {
        for (const int columns : {2, 4}) {
            const std::string name = std::string(round ? "pixelround" : "pixel") + "-1x" + std::to_string(columns);
            const auto id = "com.cyberdesktop.clock." + std::string(round ? "pixelround" : "pixel") + ".1x" +
                            std::to_string(columns);
            const Spec spec{id.c_str(), false, 1, columns, false, round ? Display::PixelRound : Display::Pixel};
            for (int theme = 0; theme < 3; ++theme) {
                auto opt = options(defaults(spec), {});
                opt.appearance = theme == 2 ? cdsdk::widgetFullColorPalette(id) : cdsdk::widgetThemePalette(theme == 1);
                opt.primary = color(opt.appearance.foreground);
                opt.secondary = color(opt.appearance.secondary);
                opt.accent = color(opt.appearance.accent);
                for (int cell : {72, 80, 88}) {
                    for (double dpi : {1., 1.25, 2.}) {
                        const int width = cell * columns, height = cell * 5 / 4;
                        const auto physicalWidth = uint32_t(std::ceil(width * dpi));
                        const auto physicalHeight = uint32_t(std::ceil(height * dpi));
                        std::vector<uint8_t> rgba(size_t(physicalWidth) * physicalHeight * 4);
                        const CdFrame canvas{sizeof(canvas),
                                             physicalWidth,
                                             physicalHeight,
                                             physicalWidth * 4,
                                             rgba.size(),
                                             rgba.data(),
                                             dpi};
                        const Rect safe{6, 6, double(width - 12), double(height - 12)};
                        renderer.resetDotMotion();
                        std::string error;
                        check(renderer.render(spec, opt, time, canvas, safe, &error),
                              "render themed preview at actual DPI");
                        checkMargins(canvas);
                        if (cell == 80 && dpi == 2) {
                            const auto folder = output / name;
                            std::filesystem::create_directories(folder);
                            const std::wstring suffix = theme == 0 ? L"light" : theme == 1 ? L"dark" : L"color";
                            check(renderer.savePng((folder / (L"preview-" + suffix + L".png")).wstring(), canvas, {}),
                                  "save real preview");
                            if (theme == 0) {
                                check(renderer.savePng((folder / L"preview.png").wstring(), canvas, {}),
                                      "save default preview");
                            }
                        }
                        ++cases;
                    }
                }
            }
        }
    }
    {
        auto opt = appearance;
        opt.appearance = cdsdk::widgetThemePalette(false);
        opt.primary = color(opt.appearance.foreground);
        opt.accent = color(opt.appearance.accent);
        std::vector<uint8_t> effectPixels(640 * 200 * 4);
        const CdFrame effectFrame{sizeof(effectFrame), 640, 200, 2560, effectPixels.size(), effectPixels.data(), 2};
        renderer.resetDotMotion();
        renderer.animateDots(time, opt, 1000, true);
        check(renderer.render(wide, opt, time, effectFrame, {6, 6, 308, 88}), "prepare effect preview");
        auto next = time;
        ++next.second;
        for (int age = 0; age <= 2400; age += 8) {
            auto clockTime = next;
            clockTime.second += age / 1000;
            renderer.animateDots(clockTime, opt, 2000 + age, true);
            check(renderer.render(wide, opt, clockTime, effectFrame, {6, 6, 308, 88}), "render particle preview");
            checkMargins(effectFrame);
            if (age == 0 || age == 80 || age == 144 || age == 200 || age == 360 || age == 440 || age == 1000 ||
                age == 1400 || age == 1800 || age == 2000 || age == 2400) {
                check(renderer.savePng((output / (L"effect-" + std::to_wstring(age) + L".png")).wstring(), effectFrame,
                                       {}),
                      "save actual particle collision state");
            }
        }
    }
    auto benchmark = [&](bool animated) {
        renderer.resetDotMotion();
        renderer.animateDots(time, appearance, 1000, animated);
        check(renderer.render(wide, appearance, time, frame, {6, 6, 308, 88}), "prepare benchmark geometry");
        auto next = time;
        ++next.second;
        renderer.animateDots(next, appearance, 2000, animated);
        const auto start = std::chrono::steady_clock::now();
        for (int index = 0; index < 30; ++index) {
            renderer.animateDots(next, appearance, 2000 + index * 16, animated);
            check(renderer.render(wide, appearance, next, frame, {6, 6, 308, 88}), "benchmark frame");
        }
        return double(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start)
                          .count()) /
               30;
    };
    staticNs = benchmark(false);
    activeNs = benchmark(true);
    std::ofstream report(output / "report.json");
    report << "{\"passed\":true,\"renderCases\":" << cases << ",\"staticCpuUs\":" << staticNs / 1000
           << ",\"physicsCpuUs\":" << activeNs / 1000
           << ",\"consecutiveSeconds\":54,\"bounceMs\":180,\"particlesMs\":2000,\"gpuMeasured\":false}\n";
    std::cout
        << "PASS " << cases
        << " theme/grid/DPI previews; 54 consecutive seconds, particle collisions, short bounce and timer lifetime\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
