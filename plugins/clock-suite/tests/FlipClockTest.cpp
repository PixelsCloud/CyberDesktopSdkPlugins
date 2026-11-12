#include <Windows.h>
#include <sdk/WindowsFonts.h>
#include <sdk/services/Environment.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <tuple>

#include "plugins/clock-suite/FlipClock.h"

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

struct Host {
    int redraws = 0;
    uint64_t next = 1;
    uint64_t unixMs = 1794484800000, monotonicMs = 1000;
    bool failAnimation = false;

    struct Timer {
        CdTimerCallback callback;
        void* user;
        uint32_t interval;
    };

    std::map<uint64_t, Timer> timers;

    static void CD_CALL redraw(void* p) {
        ++static_cast<Host*>(p)->redraws;
    }

    static CdResult CD_CALL subscribe(void* p, uint32_t ms, CdTimerCallback cb, void* user, uint64_t* token) {
        check((ms >= 16 && ms <= 1000) || ms == 3000, "clock, animation or SDK cache retirement timer");
        auto& h = *static_cast<Host*>(p);
        if (ms == 16 && h.failAnimation) {
            return CD_ERROR_INTERNAL;
        }
        *token = h.next++;
        h.timers[*token] = {cb, user, ms};
        return CD_OK;
    }

    static void CD_CALL unsubscribe(void* p, uint64_t token) {
        static_cast<Host*>(p)->timers.erase(token);
    }

    static CdResult CD_CALL environment(void* p, CdEnvironmentSnapshot* output) {
        const auto& h = *static_cast<Host*>(p);
        *output = {sizeof(*output), 1, h.unixMs, h.monotonicMs, 0, CD_ENV_THEME_LIGHT, "en-US"};
        return CD_OK;
    }

    static CdResult CD_CALL query(void*, const char* id, uint32_t version, void* table, uint32_t size) {
        if (std::strcmp(id, CD_SERVICE_ENVIRONMENT) || version != 1 || size < sizeof(CdEnvironmentApi)) {
            return CD_ERROR_UNSUPPORTED;
        }
        *static_cast<CdEnvironmentApi*>(table) = {sizeof(CdEnvironmentApi), 1, environment};
        return CD_OK;
    }

    CdServiceHostApi services{};

    size_t clockTimers() const {
        return std::count_if(timers.begin(), timers.end(), [](const auto& timer) {
            return timer.second.interval <= 1000;
        });
    }

    Host() {
        services.input.media.base = {sizeof(services), CD_PLUGIN_ABI_VERSION, redraw,   nullptr, nullptr,
                                     nullptr,          unsubscribe,           subscribe};
        services.query_service = query;
    }
};
}  // namespace

int main() {
    using namespace clockplugin;
    Spec spec{"test.flip", false, 2, 2, true};
    auto opts = options(defaults(spec), {240, 240, 240, 255});
    check(opts.seconds && opts.twelveHour && opts.flipDurationMs == 680 && opts.fontFamily == "Bahnschrift" &&
              opts.cornerRadius == 9 && opts.flipStyle == "pair" && opts.flipFineDetails,
          "precision flip clock defaults");
    opts.flipDurationMs = 500;
    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    check(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                        reinterpret_cast<IUnknown**>(factory.GetAddressOf()))),
          "font factory");
    cdsdk::WindowsFonts fonts(factory.Get());
    check(fonts.bundledAvailable("@zqk-free"), "external ZQK font file loads");
    fonts.select(factory.Get(), "@zqk-free");
    check(fonts.collection() != nullptr, "ZQK uses private collection without system installation");
    Time before{2026, 10, 12, 1, 23, 59, 59, 0}, after{2026, 10, 13, 2, 0, 0, 0, 0};
    FlipTimeline timeline;
    auto pose = timeline.sample(before, opts, 1000);
    check(!timeline.active(1000, 500) && pose.values[0].after == 11, "no startup flip");
    pose = timeline.sample(after, opts, 2000);
    check(pose.values[0].before == 11 && pose.values[0].after == 12 && pose.values[1].before == 59 &&
              pose.values[1].after == 0 && pose.values[2].after == 0,
          "midnight rollover");
    pose = timeline.sample(after, opts, 2250);
    check(pose.values[1].progress == .5 && std::abs(pose.values[0].progress - .4) < .001 && timeline.active(2250, 500),
          "hour leaf follows the minute leaf by fifty milliseconds");
    pose = timeline.sample(after, opts, 2550);
    check(pose.values[0].progress == 1 && !timeline.active(2550, 500), "hour completes after its staggered start");
    pose = timeline.sample(after, opts, 2600);
    check(pose.values[0].before == 12 && pose.values[0].after == 12, "unchanged value never restarts");
    opts.seconds = false;
    after.second = 1;
    timeline.sample(after, opts, 2700);
    check(!timeline.active(2700, 500), "hidden seconds do not animate");
    opts.twelveHour = false;
    timeline.reset(after, opts, 3000);
    check(timeline.sample(after, opts, 3000).values[0].after == 0, "24-hour zero");
    {
        auto secondsOptions = options(defaults(spec), {});
        Time secondTime{2026, 11, 12, 4, 10, 28, 59, 0};
        FlipTimeline secondsTimeline;
        secondsTimeline.reset(secondTime, secondsOptions, 1000);
        secondTime.minute = 29;
        secondTime.second = 0;
        secondsTimeline.sample(secondTime, secondsOptions, 2000);
        const auto moving = secondsTimeline.sample(secondTime, secondsOptions, 2100);
        check(moving.values[2].progress > moving.values[1].progress && moving.values[2].progress < 1,
              "seconds use a separate short flip");
        const auto rollingMinute = secondsTimeline.sample(secondTime, secondsOptions, 2300);
        check(rollingMinute.values[2].progress == 1 && rollingMinute.values[1].progress < 1 &&
                  rollingMinute.minuteBeforeSecond == 59,
              "departing minute retains its old footer after the seconds flip ends");
        check(secondsTimeline.sample(secondTime, secondsOptions, 2400).minuteBeforeSecond == 59,
              "settled seconds cannot overwrite the moving minute footer");
        secondsTimeline.reset(secondTime, secondsOptions, 3000);
        secondTime.second = 1;
        secondsTimeline.sample(secondTime, secondsOptions, 4000);
        secondsTimeline.sample(secondTime, secondsOptions, 4220);
        check(!secondsTimeline.active(4220, secondsOptions.flipDurationMs),
              "ordinary seconds release the high-frequency timer within 220ms");
    }
    check(!flipMotion(0).lower && flipMotion(0).angle == 0, "lift starts at the settled upper face");
    check(!flipSecondsMotion(0).lower && flipSecondsMotion(0).angle == 0 && flipSecondsMotion(.5).lower &&
              std::abs(flipSecondsMotion(.5).angle - 1.57079632679) < .0001 && flipSecondsMotion(1).angle == 0,
          "seconds turn around a fixed middle hinge and land without rebound");
    for (int phase = 1; phase <= 100; ++phase) {
        const auto oldHalf = flipSecondsMotion((phase - 1) / 200.);
        const auto newHalf = flipSecondsMotion(phase / 200.);
        check(newHalf.angle >= oldHalf.angle, "seconds upper leaf closes monotonically");
        check(flipSecondsMotion(.5 + phase / 200.).angle <= flipSecondsMotion(.5 + (phase - 1) / 200.).angle,
              "seconds lower leaf opens monotonically without bouncing");
    }
    check(flipMotion(.43).lower && std::abs(flipMotion(.43).angle - 1.57079632679) < .0001,
          "leaf changes face exactly at the perpendicular hinge");
    check(flipMotion(.95).lower && flipMotion(.95).angle > .01 && flipMotion(1).angle < .00001,
          "landing has a small rebound and settles to the new lower face");
    for (int phase = 0; phase <= 200; ++phase) {
        const auto motion = flipMotion(phase / 200.);
        check(std::isfinite(motion.angle) && motion.angle >= 0 && motion.angle <= 1.5707963268,
              "perspective motion never escapes its physical range");
    }
    FlipRenderer renderer;
    Renderer exporter;
    for (auto [rows, columns, w, h] :
         {std::tuple{2, 2, 136, 136}, std::tuple{2, 2, 136, 208}, std::tuple{2, 2, 184, 280}, std::tuple{1, 4, 280, 64},
          std::tuple{1, 4, 280, 100}, std::tuple{2, 4, 280, 136}, std::tuple{2, 4, 280, 208}}) {
        const Spec layoutSpec{"test.flip.layout", false, rows, columns, true};
        const auto geometry = arrangeFlip(layoutSpec, w, h, true);
        check((columns == 4 ? geometry.hours.x + geometry.hours.width < geometry.minutes.x
                            : geometry.hours.y + geometry.hours.height < geometry.minutes.y) &&
                  geometry.seconds.y + geometry.seconds.height <= h,
              "cards fit square and portrait grids");
        const auto& seconds = geometry.seconds;
        check(seconds.x >= geometry.minutes.x && seconds.y >= geometry.minutes.y &&
                  seconds.x + seconds.width <= geometry.minutes.x + geometry.minutes.width &&
                  seconds.y + seconds.height <= geometry.minutes.y + geometry.minutes.height,
              "seconds stays inside minute card");
        check(seconds.y > geometry.minutes.y + geometry.minutes.height * .5,
              "every layout places seconds in the lower right footer");
        check(geometry.minuteDigits.y + geometry.minuteDigits.height < seconds.y - geometry.minutes.y &&
                  geometry.period.y + geometry.period.height < geometry.hourDigits.y,
              "digits never overlap the period or seconds lanes");
        check(geometry.hours.x == 0 && geometry.hours.y == 0 &&
                  std::abs(geometry.minutes.x + geometry.minutes.width - w) < .001 &&
                  std::abs(geometry.minutes.y + geometry.minutes.height - h) < .001,
              "card faces use the supplied host safe area");
        for (double dpr : {1.0, 1.5, 2.0}) {
            opts.seconds = true;
            opts.twelveHour = true;
            const uint32_t pw = uint32_t(w * dpr), ph = uint32_t(h * dpr);
            std::vector<uint8_t> pixels(size_t(pw) * ph * 4 + 32, 0xCD);
            CdFrame frame{sizeof(frame), pw, ph, pw * 4, uint64_t(pixels.size() - 32), pixels.data(), dpr};
            std::vector<uint8_t> initial, previous;
            for (double progress : {0.0, .25, .5, .75, 1.0}) {
                FlipPose animation{
                    {FlipValue{11, 12, progress}, FlipValue{59, 0, progress}, FlipValue{59, 0, progress}}};
                std::string error;
                check(renderer.render(layoutSpec, opts, after, animation, frame, {}, &error), error.c_str());
                check(std::all_of(pixels.end() - 32, pixels.end(),
                                  [](uint8_t v) {
                                      return v == 0xCD;
                                  }),
                      "no out-of-bounds frame writes");
                int opaque = 0;
                for (size_t i = 0; i < frame.capacity; i += 4) {
                    check(
                        pixels[i] <= pixels[i + 3] && pixels[i + 1] <= pixels[i + 3] && pixels[i + 2] <= pixels[i + 3],
                        "premultiplied RGBA");
                    opaque += pixels[i + 3] > 220;
                }
                check(opaque > pw * ph * .6 && pixels[3] == 0, "visible cards with transparent outer canvas");
                if (previous.empty())
                    initial = pixels;
                else
                    check(previous != pixels, "successive flip phases change pixels");
                previous = pixels;
            }
            check(initial != pixels, "completed flip shows new digits");
        }
    }
    // Actual desktop grids: three cell widths, square/portrait cells, all
    // supported DPI scales, and both palettes during each half of the flip.
    int gridCases = 0;
    for (const auto [rows, columns] : {std::pair{1, 4}, std::pair{2, 2}, std::pair{2, 4}}) {
        const Spec gridSpec{"com.cyberdesktop.clock.flip.grid", false, rows, columns, true};
        for (int cell : {72, 80, 88}) {
            for (bool square : {false, true}) {
                const int w = columns * cell, h = rows * (square ? cell : cell * 5 / 4);
                for (double dpi : {1., 1.25, 1.5, 2.}) {
                    const uint32_t pw = uint32_t(std::ceil(w * dpi)), ph = uint32_t(std::ceil(h * dpi));
                    std::vector<uint8_t> pixels(size_t(pw) * ph * 4);
                    const CdFrame frame{sizeof(frame), pw, ph, pw * 4, pixels.size(), pixels.data(), dpi};
                    const Rect safe{6, 6, double(w - 12), double(h - 12)};
                    for (const auto* design : {"pair", "digits"}) {
                        for (bool dark : {false, true}) {
                            auto style = options(defaults(gridSpec), {});
                            style.flipStyle = design;
                            if (dark) {
                                style.cardColor = {32, 34, 38, 255};
                                style.primary = {242, 243, 245, 255};
                                style.secondary = {174, 180, 190, 255};
                            }
                            for (double progress : {.15, .43, .75, .95}) {
                                const FlipPose motion{{FlipValue{11, 12, progress}, FlipValue{59, 0, progress},
                                                       FlipValue{59, 0, progress}}};
                                check(renderer.render(gridSpec, style, after, motion, frame, safe), "actual grid flip");
                                for (uint32_t y = 0; y < ph; ++y) {
                                    for (uint32_t x = 0; x < pw; ++x) {
                                        if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (w - 6) * dpi ||
                                            y + .5 > (h - 6) * dpi) {
                                            check(pixels[(size_t(y) * pw + x) * 4 + 3] < 160,
                                                  "actual grid animation retains all four safe margins");
                                        }
                                    }
                                }
                            }
                            ++gridCases;
                        }
                    }
                }
            }
        }
    }
    // A cached renderer must match a fresh one after surface and theme changes.
    // Exercise both moving halves: each uses CPU sampling plus retained faces.
    for (const auto [rows, columns, w, h] :
         {std::tuple{2, 2, 136, 208}, std::tuple{1, 4, 280, 100}, std::tuple{2, 4, 280, 208}}) {
        const Spec layoutSpec{"test.flip.cache", false, rows, columns, true};
        for (double dpi : {1., 1.25, 1.5, 2., 1.}) {
            for (bool light : {false, true}) {
                auto appearance = options(defaults(layoutSpec), {240, 240, 240, 255});
                appearance.cardColor = light ? CdColor{235, 230, 218, 255} : CdColor{35, 40, 48, 255};
                const uint32_t pw = uint32_t((w + 16) * dpi), ph = uint32_t((h + 16) * dpi);
                std::vector<uint8_t> pixels(size_t(pw) * ph * 4), reference(pixels.size());
                CdFrame frame{sizeof(frame), pw, ph, pw * 4, pixels.size(), pixels.data(), dpi};
                auto expected = frame;
                expected.rgba = reference.data();
                FlipRenderer fresh;
                for (double progress : {.25, .75}) {
                    const FlipPose animation{
                        {FlipValue{11, 12, progress}, FlipValue{59, 0, progress}, FlipValue{59, 0, progress}}};
                    const Rect safe{8, 8, double(w), double(h)};
                    check(fresh.render(layoutSpec, appearance, after, animation, expected, safe),
                          "fresh flip cache reference");
                    check(renderer.render(layoutSpec, appearance, after, animation, frame, safe) && pixels == reference,
                          "flip cache matches fresh rendering after DPI and palette changes");
                    check(renderer.render(layoutSpec, appearance, after, animation, frame, safe) && pixels == reference,
                          "repeated flip sampling retains independent old and new faces");
                    check(pixels[3] == 0 && pixels.back() == 0, "flip face cache respects host padding");
                }
            }
        }
    }
    // Animation endpoints must match settled cards, including noon/midnight.
    for (const auto* design : {"pair", "digits"}) {
        for (int hour : {0, 12}) {
            const Spec layoutSpec{"com.cyberdesktop.clock.flip.2x4", false, 2, 4, true};
            auto appearance = options(defaults(layoutSpec), {});
            appearance.language = "en";
            appearance.flipStyle = design;
            const Time previousTime{2026, 11, 12, 4, hour == 0 ? 23 : 11, 59, 59, 0};
            const Time nextTime{2026, 11, 12, 4, hour, 0, 0, 0};
            std::vector<uint8_t> pixels(640 * 400 * 4), reference(pixels.size());
            const CdFrame frame{sizeof(frame), 640, 400, 640 * 4, pixels.size(), pixels.data(), 2};
            auto expected = frame;
            expected.rgba = reference.data();
            const Rect safe{6, 6, 308, 188};
            const FlipPose settledBefore{{FlipValue{11, 11, 1}, FlipValue{59, 59, 1}, FlipValue{59, 59, 1}}};
            const FlipPose settledAfter{{FlipValue{12, 12, 1}, FlipValue{0, 0, 1}, FlipValue{0, 0, 1}}};
            for (double progress : {0., 1.}) {
                const FlipPose animation{
                    {FlipValue{11, 12, progress}, FlipValue{59, 0, progress}, FlipValue{59, 0, progress}}};
                check(renderer.render(layoutSpec, appearance, progress == 0 ? previousTime : nextTime,
                                      progress == 0 ? settledBefore : settledAfter, expected, safe),
                      "settled endpoint");
                check(renderer.render(layoutSpec, appearance, nextTime, animation, frame, safe) && pixels == reference,
                      "flip endpoints preserve the complete face including AM/PM and seconds");
            }
            const FlipPose motion{{FlipValue{11, 12, .25}, FlipValue{59, 0, .75}, FlipValue{59, 0, .25}}};
            check(renderer.render(layoutSpec, appearance, nextTime, motion, frame, safe), "projection warmup");
            const auto allocations = renderer.cacheUsage().projectionAllocations;
            for (int step = 1; step < 20; ++step) {
                auto animation = motion;
                for (auto& value : animation.values) {
                    value.progress = step / 20.;
                }
                check(renderer.render(layoutSpec, appearance, nextTime, animation, frame, safe),
                      "continuous flap motion");
                const auto cache = renderer.cacheUsage();
                check(cache.faceCount <= 24 && cache.faceBytes <= 12 * 1024 * 1024 &&
                          cache.projectionAllocations == allocations,
                      "warm animation reuses bounded CPU buffers and D2D bitmaps");
                for (uint32_t y = 0; y < frame.height; ++y) {
                    for (uint32_t x = 0; x < frame.width; ++x) {
                        if (x < 12 || y < 12 || x >= frame.width - 12 || y >= frame.height - 12) {
                            check(pixels[(size_t(y) * frame.width + x) * 4 + 3] == 0,
                                  "the complete animated shape respects six-pixel margins");
                        }
                    }
                }
            }
        }
    }
    // Switch collections, language and fit sizes on one retained renderer.
    for (const auto* family : {"@zqk-free", "Segoe UI", "@zqk-free"}) {
        for (const auto* language : {"en", "zh-CN"}) {
            for (double size : {60., 100., 160.}) {
                const Spec layoutSpec{"test.flip.fonts", false, 2, 4, true};
                auto appearance = options(defaults(layoutSpec), {240, 240, 240, 255});
                appearance.fontFamily = family;
                appearance.language = language;
                appearance.sizePercent = size;
                std::vector<uint8_t> pixels(350 * 260 * 4), reference(pixels.size());
                CdFrame frame{sizeof(frame), 350, 260, 350 * 4, pixels.size(), pixels.data(), 1.25};
                auto expected = frame;
                expected.rgba = reference.data();
                FlipRenderer fresh;
                const FlipPose animation{{FlipValue{11, 12, .25}, FlipValue{59, 0, .75}, FlipValue{59, 0, .75}}};
                check(fresh.render(layoutSpec, appearance, after, animation, expected, {}),
                      "fresh fitted text reference");
                check(renderer.render(layoutSpec, appearance, after, animation, frame, {}) && pixels == reference,
                      "font collection, language and fitted size changes preserve face rendering");
            }
        }
    }
    {
        const Spec secondsSpec{"com.cyberdesktop.clock.flip.2x4", false, 2, 4, true};
        const auto appearance = options(defaults(secondsSpec), {});
        const Rect safe{6, 6, 308, 188};
        const auto footer = arrangeFlip(secondsSpec, safe.width, safe.height, true).seconds;
        std::vector<uint8_t> pixels(640 * 400 * 4), reference(pixels.size());
        const CdFrame frame{sizeof(frame), 640, 400, 640 * 4, pixels.size(), pixels.data(), 2};
        const Time time{2026, 11, 12, 4, 10, 28, 0, 0};
        const FlipPose idle{{FlipValue{10, 10, 1}, FlipValue{28, 28, 1}, FlipValue{59, 59, 1}}};
        check(renderer.render(secondsSpec, appearance, time, idle, frame, safe), "seconds baseline");
        reference = pixels;
        const FlipPose next{{FlipValue{10, 10, 1}, FlipValue{28, 28, 1}, FlipValue{0, 0, 1}}};
        check(renderer.render(secondsSpec, appearance, time, next, frame, safe), "seconds settled next face");
        const auto nextPixels = pixels;
        for (double progress : {0., .25, .5, .75, 1.}) {
            const FlipPose roll{{FlipValue{10, 10, 1}, FlipValue{28, 28, 1}, FlipValue{59, 0, progress}}};
            check(renderer.render(secondsSpec, appearance, time, roll, frame, safe), "fixed-hinge seconds flip");
            for (uint32_t y = 0; y < frame.height; ++y) {
                for (uint32_t x = 0; x < frame.width; ++x) {
                    if (x < (safe.x + footer.x) * 2 - 2 || x > (safe.x + footer.x + footer.width) * 2 + 2 ||
                        y < (safe.y + footer.y) * 2 - 2 || y > (safe.y + footer.y + footer.height) * 2 + 2) {
                        const size_t at = (size_t(y) * frame.width + x) * 4;
                        check(std::equal(pixels.begin() + at, pixels.begin() + at + 4, reference.begin() + at),
                              "seconds flip cannot move or dirty the main clock faces");
                    }
                    if (progress == .5 && x > (safe.x + footer.x) * 2 + 1 &&
                        x < (safe.x + footer.x + footer.width) * 2 - 1 && y > (safe.y + footer.y) * 2 + 1 &&
                        y < (safe.y + footer.y + footer.height) * 2 - 1) {
                        const double hinge = (safe.y + footer.y + footer.height * .5) * 2;
                        if (std::abs(y + .5 - hinge) > 1) {
                            const auto& expected = y + .5 < hinge ? nextPixels : reference;
                            const size_t at = (size_t(y) * frame.width + x) * 4;
                            for (size_t channel = 0; channel < 4; ++channel) {
                                check(std::abs(int(pixels[at + channel]) - int(expected[at + channel])) <= 1,
                                      "hinge exposes the stationary new top and old bottom without scrolling");
                            }
                        }
                    }
                }
            }
        }
    }
    Host host;
    CdInstanceApi api{};
    CdCreateContext context{sizeof(context), 1, spec.id, "flip-instance", "", &host.services.input.media.base, &host};
    check(create(spec, &context, &api, sizeof(api)) == CD_OK, "create flip instance");
    std::vector<uint8_t> pixels(136 * 208 * 4);
    CdFrame frame{sizeof(frame), 136, 208, 136 * 4, uint64_t(pixels.size()), pixels.data(), 1};
    check(api.render(api.instance, &frame) == CD_OK, "host render");
    check(host.clockTimers() == 1 && host.timers.begin()->second.interval == 1000,
          "settled clock has only a one-second timer");
    host.unixMs += 1000;
    host.monotonicMs += 1000;
    check(api.render(api.instance, &frame) == CD_OK && host.clockTimers() == 2,
          "changed seconds starts a separate animation timer");
    host.monotonicMs += 100;
    check(api.render(api.instance, &frame) == CD_OK && host.clockTimers() == 2, "host renders the moving seconds flip");
    api.set_paused(api.instance, 1);
    check(host.clockTimers() == 0, "pause removes clock and animation timers");
    check(api.render(api.instance, &frame) == CD_OK, "paused render");
    const auto frozen = pixels;
    Sleep(80);
    check(api.render(api.instance, &frame) == CD_OK && pixels == frozen, "pause freezes animation and time");
    CdSettingValue duration{sizeof(duration), CD_SETTING_NUMBER, "flip_duration", 0, 199, nullptr};
    check(api.apply_settings(api.instance, &duration, 1) == CD_ERROR_ARGUMENT, "invalid duration rejected");
    duration.number = 800;
    check(api.apply_settings(api.instance, &duration, 1) == CD_OK, "duration setting accepted");
    CdSettingValue saved{};
    check(api.get_setting(api.instance, "flip_duration", &saved, sizeof(saved)) == CD_OK && saved.number == 800,
          "duration persisted");
    api.set_paused(api.instance, 0);
    check(host.clockTimers() == 1, "resume has one clock timer");
    check(api.render(api.instance, &frame) == CD_OK, "resume current time");
    host.unixMs += 1000;
    host.monotonicMs += 1000;
    check(api.render(api.instance, &frame) == CD_OK && host.clockTimers() == 2, "resume animation can start");
    host.monotonicMs += 800;
    check(api.render(api.instance, &frame) == CD_OK && host.clockTimers() == 1,
          "completion releases high-frequency timer without replacing the wall clock");
    host.failAnimation = true;
    host.unixMs += 1000;
    host.monotonicMs += 1000;
    check(api.render(api.instance, &frame) == CD_OK && host.clockTimers() == 1,
          "failed animation subscription settles to current time");
    host.failAnimation = false;
    CdSettingValue seconds{sizeof(seconds), CD_SETTING_TOGGLE, "seconds", 0, 0, nullptr};
    check(api.apply_settings(api.instance, &seconds, 1) == CD_OK, "hide seconds");
    check(api.render(api.instance, &frame) == CD_OK, "hide seconds frame");
    CdSettingValue style{sizeof(style), CD_SETTING_CHOICE, "flip_style", 0, 0, "digits"};
    check(api.apply_settings(api.instance, &style, 1) == CD_OK && api.render(api.instance, &frame) == CD_OK,
          "individual digit design is selectable on the live instance");
    style.text = "unknown";
    check(api.apply_settings(api.instance, &style, 1) == CD_ERROR_ARGUMENT, "unknown flip design rejected");
    const auto redraws = host.redraws;
    const auto timer = std::find_if(host.timers.begin(), host.timers.end(), [](const auto& entry) {
                           return entry.second.interval <= 1000;
                       })->second;
    timer.callback(timer.user, 0);
    check(host.redraws == redraws, "idle animation timer avoids redraw");
    api.destroy(api.instance);
    check(host.timers.empty(), "destroy releases timer");
    renderer.trimCaches();
    const auto cache = renderer.cacheUsage();
    check(cache.faceCount == 0 && cache.faceBytes == 0 && cache.projectionBytes == 0,
          "idle retirement releases faces and projection buffers");
    std::cout << "Flip clock: precision paired/digit leaves, custom fonts, 3 layouts, rollover/rebound, " << gridCases
              << " actual grid/palette/DPI cases, bounded caches, timers/pause/settings PASS\n";
}
