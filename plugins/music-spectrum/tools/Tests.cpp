#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/Native.h>
#include <d3d11.h>
#include <sdk/Appearance.h>
#include <sdk/services/DataServices.h>
#include <sdk/services/Environment.h>
#include <sdk/services/RenderOutput.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "plugins/music-spectrum/Instance.h"
#include "plugins/music-spectrum/Pattern.h"
#include "plugins/music-spectrum/Renderer.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"
#include "plugins/widget-suite/Widget.h"

namespace {
using namespace musicspectrum;

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

cdsdk::WidgetAppearance appearance(Kind kind, const char* theme) {
    const auto stock = !std::strcmp(theme, "color") ? cdsdk::widgetFullColorPalette(pluginId(kind))
                                                    : cdsdk::widgetThemePalette(!std::strcmp(theme, "dark"));
    return spectrumPalette(kind, stock);
}

View preview(Kind kind) {
    View view;
    view.count = bandCount(kind);
    const std::array<float, 32> bilateral{.08f, .16f, .3f,  .48f, .73f, .92f, .78f, .62f, .52f, .76f, 1,
                                          .86f, .6f,  .4f,  .53f, .78f, .92f, .64f, .5f,  .31f, .62f, .78f,
                                          .55f, .35f, .27f, .43f, .63f, .48f, .33f, .26f, .31f, .22f};
    const std::array<float, 12> segmented{.23f, .46f, .78f, .96f, .61f, .39f, .69f, .92f, .82f, .52f, .31f, .18f};
    for (size_t i = 0; i < view.count; ++i) {
        if (kind == Kind::Crystal) {
            const double position = double(i) / (view.count - 1);
            const double phase = double(i / 8) * .8;
            view.levels[i] =
                float(std::clamp(.16 + .43 * std::exp(-std::pow((position - .24) / .16, 2)) +
                                     .30 * std::exp(-std::pow((position - .68) / .20, 2)) +
                                     .15 * std::sin(double(i) * 1.65 + phase) + .09 * std::cos(double(i) * .67 - phase),
                                 .08, 1.));
        } else if (kind == Kind::Heart) {
            const double position = double(i) / (view.count - 1);
            view.levels[i] = float(std::clamp(.20 + .45 * std::exp(-std::pow((position - .25) / .17, 2)) +
                                                  .25 * std::exp(-std::pow((position - .73) / .18, 2)) +
                                                  .13 * std::sin(double(i) * 1.73) + .08 * std::cos(double(i) * .63),
                                              .08, 1.));
        } else if (kind == Kind::Square || kind == Kind::Spiral || kind == Kind::Zigzag) {
            const double position = double(i) / (view.count - 1);
            const double phase = kind == Kind::Square ? 1.6 : (kind == Kind::Spiral ? 1.5 : .5);
            view.levels[i] =
                float(std::clamp(.16 + .43 * std::exp(-std::pow((position - .24) / .16, 2)) +
                                     .30 * std::exp(-std::pow((position - .68) / .20, 2)) +
                                     .15 * std::sin(double(i) * 1.65 + phase) + .09 * std::cos(double(i) * .67 - phase),
                                 .08, 1.));
        } else {
            view.levels[i] = kind == Kind::Bilateral ? bilateral[i] : segmented[i];
        }
        view.peaks[i] = std::min(1.f, view.levels[i] + .04f);
    }
    return view;
}

RhythmFrame rhythmPreview(Kind kind) {
    if (!isRhythm(kind)) {
        return {};
    }
    Rhythm model(kind);
    for (int tick = 0; tick < 75; ++tick) {
        std::array<float, 63> data{};
        if (tick % 36 == 0) {
            data[6] = .9f;
        }
        if (tick % 36 == 18) {
            data[30] = .8f;
        }
        if (tick % 9 == 0) {
            data[55] = .75f;
        }
        model.feed(data, 0);
        model.advance(1. / 30, false, 1.8);
    }
    return model.frame();
}

void rhythmSignals() {
    for (const auto kind : {Kind::Drum, Kind::Flaps, Kind::Pads, Kind::Trail}) {
        for (size_t channel = 0; channel < 3; ++channel) {
            Rhythm model(kind);
            std::array<float, 63> data{};
            constexpr std::array<size_t, 3> bands{6, 30, 55};
            data[bands[channel]] = .8f;
            model.feed(data, 0);
            check(model.advance(1. / 30, false, 1.8), "native FFT sampleRate=0 produces a visible attack");
            for (size_t i = 0; i < 3; ++i) {
                check(model.frame().hits[i] == (i == channel ? 1u : 0u),
                      "low/mid/high detector events remain independent");
            }
            for (int tick = 0; tick < 60; ++tick) {
                model.feed(data, 0);
                model.advance(1. / 30, false, 1.8);
            }
            check(model.frame().hits[channel] == 1, "a held tone cannot manufacture periodic beats");
            data.fill(0);
            for (int tick = 0; tick < 120; ++tick) {
                model.feed(data, 0);
                model.advance(1. / 30, true, 1.8);
            }
            check(!model.active() && model.frame().count == 0, "silence drains every pulse and bounded history");
            const auto before = model.frame().hits;
            check(!model.advance(1. / 30, true, 1.8), "resting silence does not invalidate an unchanged widget");
            data[bands[channel]] = .8f;
            model.feed(data, 0);
            data.fill(0);
            model.feed(data, 0);
            model.advance(1. / 30, false, 1.8);
            check(model.frame().hits[channel] == before[channel] + 1,
                  "transient maximum survives a zero callback before the next display update");
        }
        Rhythm model(kind);
        for (int tick = 0; tick < 120; ++tick) {
            std::array<float, 63> data{};
            if (tick % 15 == 0) {
                data[6] = .8f;
            }
            model.feed(data, 0);
            model.advance(1. / 30, false, 1.8);
        }
        check(model.frame().hits[0] == 8, "120 BPM controlled audio delivers exactly eight onsets in four seconds");
    }
    Rhythm history(Kind::Trail);
    for (int tick = 0; tick < 600; ++tick) {
        std::array<float, 63> data{};
        if (tick % 3 == 0) {
            data[6] = data[30] = data[55] = .8f;
        }
        history.feed(data, 0);
        history.advance(1. / 30, false, 1.8);
        check(history.frame().count <= history.frame().marks.size(), "dense rhythms retain a fixed 128-mark budget");
    }
    check(history.frame().hits[0] > 50 && history.frame().hits[1] > 50 && history.frame().hits[2] > 50,
          "rapid repeated attacks remain live across all three registers");
}

void fixedBands() {
    for (const auto kind : {Kind::Bilateral, Kind::Segmented, Kind::Crystal, Kind::Square, Kind::Spiral, Kind::Zigzag,
                            Kind::Drum, Kind::Flaps, Kind::Pads, Kind::Trail, Kind::Heart}) {
        if (isRhythm(kind)) {
            continue;
        }
        for (size_t band = 0; band < 63; ++band) {
            widgetplugin::Spectrum spectrum;
            std::array<float, 63> data{};
            data[band] = .8f;
            spectrum.feed(data.data(), uint32_t(data.size()));
            spectrum.advance(.033f, false, 1, 170);
            const auto view = spectrumView(kind, spectrum);
            size_t active = 0;
            for (size_t i = 0; i < view.count; ++i) {
                active += view.levels[i] > .01f;
                if (view.levels[i] > .01f) {
                    if (kind == Kind::Spiral || kind == Kind::Heart) {
                        const double position = double(i) * 62 / (view.count - 1);
                        check(std::abs(position - double(band)) < 1,
                              "spiral interpolation affects only neighboring fixed frequency positions");
                    } else {
                        check(band >= i * 63 / view.count && band < (i + 1) * 63 / view.count,
                              "an isolated FFT band lights only its fixed column/row");
                    }
                }
            }
            check((kind == Kind::Spiral || kind == Kind::Heart) ? active >= 1 && active <= 5 : active == 1,
                  "all 63 bands are covered locally, including endpoints and the 128-bar interpolated spiral");
            spectrum.input.fill(0);
            spectrum.advance(.033f, false, 1, 170);
            const auto release = spectrumView(kind, spectrum);
            check(*std::max_element(release.peaks.begin(), release.peaks.end()) >
                      *std::max_element(release.levels.begin(), release.levels.end()),
                  "peak lingers after attack");
            for (int i = 0; i < 150; ++i) {
                spectrum.advance(.033f, true, 1, 170);
            }
            const auto silent = spectrumView(kind, spectrum);
            check(std::all_of(silent.peaks.begin(), silent.peaks.end(),
                              [](float x) {
                                  return x == 0;
                              }),
                  "stale input fully releases both bars and peak markers");
        }
    }
}

struct Host {
    struct Audio {
        CdAudioCallback callback;
        void* user;
    };

    struct Timer {
        CdTimerCallback callback;
        void* user;
    };

    CdServiceHostApi api{};
    std::map<uint64_t, Audio> audio;
    std::map<uint64_t, Timer> timers;
    std::set<uint64_t> status;
    uint64_t token = 0, now = 1000, redraws = 0;
    Host();
    static CdResult CD_CALL query(void*, const char*, uint32_t, void*, uint32_t);
    void step(float volume, int band = -1, bool deliver = true);
};

Host::Host() {
    api.input.media.base = {
        sizeof(api),
        1,
        [](void* context) {
            ++static_cast<Host*>(context)->redraws;
        },
        nullptr,
        nullptr,
        nullptr,
        [](void* context, uint64_t token) {
            auto& host = *static_cast<Host*>(context);
            host.audio.erase(token);
            host.timers.erase(token);
            host.status.erase(token);
        },
        [](void* context, uint32_t interval, CdTimerCallback callback, void* user, uint64_t* token) -> CdResult {
            if (interval != 33) {
                return CD_ERROR_ARGUMENT;
            }
            auto& host = *static_cast<Host*>(context);
            *token = ++host.token;
            host.timers.emplace(*token, Timer{callback, user});
            return CD_OK;
        }};
    api.query_service = query;
}

CdResult CD_CALL Host::query(void*, const char* id, uint32_t version, void* value, uint32_t size) {
    if (version != 1) {
        return CD_ERROR_VERSION;
    }
    if (!std::strcmp(id, CD_SERVICE_ENVIRONMENT) && size >= sizeof(CdEnvironmentApi)) {
        *static_cast<CdEnvironmentApi*>(value) = {sizeof(CdEnvironmentApi), 1,
                                                  [](void* pointer, CdEnvironmentSnapshot* snapshot) -> CdResult {
                                                      snapshot->version = 1;
                                                      snapshot->monotonic_ms = static_cast<Host*>(pointer)->now;
                                                      snapshot->unix_ms = 1794542400000;
                                                      snapshot->theme = CD_ENV_THEME_LIGHT;
                                                      return CD_OK;
                                                  }};
        return CD_OK;
    }
    if (!std::strcmp(id, CD_SERVICE_FFT) && size >= sizeof(CdAudioServiceApi)) {
        *static_cast<CdAudioServiceApi*>(value) = {
            sizeof(CdAudioServiceApi), 1,
            [](void* pointer, const CdAudioOptions* options, CdAudioCallback callback, void* user,
               uint64_t* token) -> CdResult {
                if (options->fft_bands != 63 || options->max_fps != 30) {
                    return CD_ERROR_ARGUMENT;
                }
                auto& host = *static_cast<Host*>(pointer);
                *token = ++host.token;
                host.audio.emplace(*token, Audio{callback, user});
                return CD_OK;
            },
            [](void* pointer, const CdAudioOptions*, CdAudioStatusCallback, void*, uint64_t* token) -> CdResult {
                auto& host = *static_cast<Host*>(pointer);
                *token = ++host.token;
                host.status.insert(*token);
                return CD_OK;
            }};
        return CD_OK;
    }
    return CD_ERROR_UNSUPPORTED;
}

void Host::step(float volume, int band, bool deliver) {
    now += 33;
    std::array<float, 63> bands;
    bands.fill(volume);
    if (band >= 0) {
        bands.fill(0);
        bands[size_t(band)] = volume;
    }
    const auto watches = audio;
    for (const auto& [id, subscription] : watches) {
        if (!deliver) {
            continue;
        }
        if (audio.contains(id)) {
            // NativeInstance::AudioSink::onFft supplies no PCM sample rate.
            subscription.callback(subscription.user, bands.data(), uint32_t(bands.size()), 0, 0);
        }
    }
    const auto clock = timers;
    for (const auto& [id, subscription] : clock) {
        if (timers.contains(id)) {
            subscription.callback(subscription.user, now);
        }
    }
}

void lifecycle() {
    for (const auto kind : {Kind::Bilateral, Kind::Segmented, Kind::Crystal, Kind::Square, Kind::Spiral, Kind::Zigzag,
                            Kind::Drum, Kind::Flaps, Kind::Pads, Kind::Trail, Kind::Heart}) {
        Host host;
        {
            const CdCreateContext context{
                sizeof(context), 1, pluginId(kind), "test", "", &host.api.input.media.base, &host};
            Instance instance(context);
            const uint32_t width = uint32_t(logicalWidth(kind));
            std::vector<uint8_t> pixels(size_t(width) * 200 * 4), silent;
            const CdFrame frame{sizeof(frame), width, 200, width * 4, pixels.size(), pixels.data(), 1};
            check(host.audio.size() == 1 && host.status.size() == 1 && host.timers.empty(),
                  "starts without an idle timer");
            check(instance.render(frame) == CD_OK, "idle frame renders");
            silent = pixels;
            for (int i = 0; i < 12; ++i) {
                host.step(.7f, isRhythm(kind) ? 6 : 0);
                check(instance.render(frame) == CD_OK, "native FFT callback sampleRate=0 drives both views");
            }
            check(pixels != silent, "first frequency produces a visible bar/segment change");
            for (int i = 0; i < 180; ++i) {
                host.step(0, -1, false);
                instance.render(frame);
            }
            check(host.timers.empty(), "missing audio callback decays and stops instead of freezing high");
            const auto redraws = host.redraws;
            for (int i = 0; i < 30; ++i) {
                host.step(0);
            }
            check(host.redraws == redraws && host.timers.empty(), "silent FFT creates neither timers nor redraws");
            host.step(.8f, 62);
            check(!host.timers.empty(), "last frequency wakes after silence");
            instance.render(frame);
            instance.setPaused(true);
            check(host.audio.empty() && host.status.empty() && host.timers.empty(), "hide releases every subscription");
            host.now += 10000;
            instance.setPaused(false);
            host.step(.5f, 30);
            check(instance.render(frame) == CD_OK, "resume restores audio without elapsed hidden time");
            const CdSettingValue reduce{sizeof(reduce), CD_SETTING_TOGGLE, "reduced_motion", 1};
            check(instance.applySettings(&reduce, 1) == CD_OK && host.audio.empty() && host.timers.empty(),
                  "reduced motion releases audio and animation work");
            const CdSettingValue restore{sizeof(restore), CD_SETTING_TOGGLE, "reduced_motion", 0};
            check(instance.applySettings(&restore, 1) == CD_OK, "motion can be restored");
            for (int tick = 0; tick < 4; ++tick) {
                host.step(.8f);
                instance.render(frame);
            }
            for (const char* theme : {"dark", "color", "light"}) {
                const auto stock = !std::strcmp(theme, "color")
                                       ? cdsdk::widgetFullColorPalette(pluginId(kind))
                                       : cdsdk::widgetThemePalette(!std::strcmp(theme, "dark"));
                const std::array<CdSettingValue, 7> values{
                    {{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", stock.surface},
                     {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", stock.gradientEnd},
                     {sizeof(CdSettingValue), CD_SETTING_CHOICE, "background_fill", 0, 0,
                      stock.gradient ? "linear" : "solid"},
                     {sizeof(CdSettingValue), CD_SETTING_INTEGER, "background_gradient_angle",
                      int64_t(stock.gradientAngle)},
                     {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", stock.accent},
                     {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", stock.secondary},
                     {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", stock.foreground}}};
                // Desktop applies only the palette roles exposed by a descriptor.
                const auto count = usesThirdColor(kind) ? 7u : 6u;
                check(instance.applySettings(values.data(), count) == CD_OK && instance.render(frame) == CD_OK,
                      "real Desktop theme values apply through exposed settings fields");
                const auto expected = appearance(kind, theme);
                check(instance.settings.at("background").integer == expected.surface &&
                          instance.settings.at("accent").integer == expected.accent &&
                          instance.settings.at("secondary").integer == expected.secondary,
                      "live stock theme colors agree with exported previews even when unused roles are absent");
            }
            const auto earlier = pixels;
            const CdSettingValue custom{sizeof(custom), CD_SETTING_COLOR, "accent", 0xD77CB6FF};
            check(instance.applySettings(&custom, 1) == CD_OK && instance.render(frame) == CD_OK,
                  "custom colors apply to the live instance");
            check(instance.settings.at("accent").integer == 0xD77CB6FF && pixels != earlier,
                  "custom palette is preserved");
        }
        check(host.audio.empty() && host.status.empty() && host.timers.empty(),
              "destroy releases callbacks before unload");
    }
}

void rendering(const std::filesystem::path& output, std::optional<Kind> selectedKind = {}) {
    std::ofstream timing(output / "cpu.csv");
    timing << "kind,width,height,dpr,cpu_offscreen_mean_ms\n";
    for (const auto kind : {Kind::Bilateral, Kind::Segmented, Kind::Crystal, Kind::Square, Kind::Spiral, Kind::Zigzag,
                            Kind::Drum, Kind::Flaps, Kind::Pads, Kind::Trail, Kind::Heart}) {
        if (selectedKind && kind != *selectedKind) {
            continue;
        }
        Renderer renderer;
        const auto view = preview(kind);
        const auto rhythm = rhythmPreview(kind);
        const auto name = packageFolder(kind);
        for (const auto [cell, dpi] : {std::pair{72, 1.}, std::pair{80, 1.}, std::pair{88, 1.5}, std::pair{80, 2.}}) {
            const uint32_t width = uint32_t(std::lround((logicalWidth(kind) / 80) * cell * dpi));
            const uint32_t height = uint32_t(std::lround(2 * cell * 1.25 * dpi));
            std::vector<uint8_t> pixels(size_t(width) * height * 4), previous;
            const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
            for (const char* theme : {"light", "dark", "color"}) {
                renderer.configure(appearance(kind, theme));
                check(renderer.render(kind, view, frame, {}, &rhythm), "actual render at supported grid/DPI/theme");
                check(previous.empty() || pixels != previous, "theme previews have different real colors");
                previous = pixels;
                const auto alpha = [&](uint32_t x, uint32_t y) {
                    return pixels[(size_t(y) * width + x) * 4 + 3];
                };
                check(alpha(uint32_t(6 * dpi + 1), height / 2) > 230 &&
                          alpha(width - uint32_t(6 * dpi) - 2, height / 2) > 230 &&
                          alpha(width / 2, uint32_t(6 * dpi + 1)) > 230 &&
                          alpha(width / 2, height - uint32_t(6 * dpi) - 2) > 230,
                      "all four body edges retain exactly six logical pixels");
                check(alpha(0, height / 2) < 100 && alpha(width - 1, height / 2) < 100 && alpha(width / 2, 0) < 100 &&
                          alpha(width / 2, height - 1) < 100,
                      "only a faint shadow enters outer margins");
                if (cell == 80 && dpi == 1) {
                    check(renderer.save((output / (std::string(name) + "-" + theme + ".png")).wstring(), frame),
                          "export actual production theme previews");
                }
            }
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 30; ++i) {
                check(renderer.render(kind, view, frame, {}, &rhythm), "warm repeated render");
            }
            timing << int(kind) << ',' << width << ',' << height << ',' << dpi << ','
                   << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 30
                   << '\n';
        }
    }
}

void compactLayouts(const std::filesystem::path& output, bool zigzagOnly = false) {
    for (const auto kind : {Kind::Flaps, Kind::Trail, Kind::Zigzag, Kind::Bilateral}) {
        if (zigzagOnly && kind != Kind::Zigzag) {
            continue;
        }
        Renderer renderer;
        const auto view = preview(kind);
        const auto designRhythm = rhythmPreview(kind);
        auto rhythm = rhythmPreview(kind);
        rhythm.pulse = {1, 1, 1};
        rhythm.strength = {1, 1, 1};
        rhythm.age = {0, 0, 0};
        if (kind == Kind::Trail) {
            rhythm.count = 3;
            for (unsigned channel = 0; channel < 3; ++channel) {
                rhythm.marks[channel] = {0, 1, channel};
            }
        }
        for (const uint32_t logicalHeight : {100u, 200u}) {
            for (const double dpi : {1., 1.5, 2.}) {
                const uint32_t width = uint32_t(320 * dpi), height = uint32_t(logicalHeight * dpi);
                std::vector<uint8_t> pixels(size_t(width) * height * 4);
                const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                for (const char* theme : {"light", "dark", "color"}) {
                    auto style = appearance(kind, theme);
                    renderer.configure(style);
                    check(renderer.render(kind, view, frame, {}, &designRhythm, logicalHeight / 100),
                          "4x1/4x2 both render at actual dimensions and all themes/DPI");
                    if (dpi == 1) {
                        const auto name = std::string(packageFolder(kind)) + "-4x" +
                                          std::to_string(logicalHeight / 100) + "-" + theme + ".png";
                        check(renderer.save((output / name).wstring(), frame), "export actual compact layout preview");
                    }
                }
                auto style = appearance(kind, "light");
                style.background = false;
                renderer.configure(style);
                auto full = view;
                full.levels.fill(1);
                full.peaks.fill(1);
                check(renderer.render(kind, full, frame, {}, &rhythm, logicalHeight / 100),
                      "full-amplitude transparent layout");
                for (uint32_t y = 0; y < height; ++y) {
                    for (uint32_t x = 0; x < width; ++x) {
                        if (x < 6 * dpi || x >= width - 6 * dpi || y < 6 * dpi || y >= height - 6 * dpi) {
                            check(pixels[(size_t(y) * width + x) * 4 + 3] == 0,
                                  "compact full-motion envelope preserves all four 6px margins");
                        }
                    }
                }
                if (kind == Kind::Flaps && dpi == 1) {
                    const uint32_t baseline = logicalHeight == 100 ? 77 : 141;
                    unsigned segments = 0, run = 0, first = width, last = 0;
                    for (uint32_t x = 0; x <= width; ++x) {
                        const bool opaque = x < width && pixels[(size_t(baseline) * width + x) * 4 + 3] >= 128;
                        if (opaque) {
                            ++run;
                            first = std::min(first, x);
                            last = x;
                        }
                        if (!opaque && run) {
                            ++segments;
                            check(run <= 6, "flap feet are one-third of their previous 16px width");
                            run = 0;
                        }
                    }
                    check(segments == 30, "both layouts display thirty separated narrow flap feet");
                    check(first <= 16 && width - 1 - last <= 16,
                          "flaps fill the horizontal space while retaining comfortable edge padding");
                }
                if (kind == Kind::Trail && dpi == 1) {
                    const auto row = logicalHeight == 100 ? 25u : 58u;
                    uint32_t first = width, last = 0;
                    for (uint32_t x = 0; x < width; ++x) {
                        if (pixels[(size_t(row) * width + x) * 4 + 3] > 32) {
                            first = std::min(first, x);
                            last = x;
                        }
                    }
                    check(first <= 18 && width - 1 - last <= 18,
                          "trail tracks use the available width rather than leaving wide side gutters");
                }
            }
        }
        Host host;
        const CdCreateContext context{
            sizeof(context), 1, pluginId(kind), "test", "", &host.api.input.media.base, &host};
        Instance instance(context);
        for (int tick = 0; tick < 5; ++tick) {
            host.step(.8f, 6);
        }
        const auto watches = host.audio.size(), timers = host.timers.size();
        for (const uint32_t rows : {1u, 2u, 1u}) {
            CdLayout layout{};
            layout.struct_size = sizeof(layout);
            layout.cell_count = 4 * rows;
            layout.logical_width = 320;
            layout.logical_height = rows * 100;
            layout.safe_content = {6, 6, 308, double(rows * 100 - 12)};
            instance.layoutChanged(layout);
            std::vector<uint8_t> pixels(size_t(320) * rows * 100 * 4);
            const CdFrame frame{sizeof(frame), 320, rows * 100, 1280, pixels.size(), pixels.data(), 1};
            check(instance.render(frame) == CD_OK, "live instance resizes between declared layouts");
            check(host.audio.size() == watches && host.timers.size() == timers,
                  "layout changes retain the audio/model lifecycle instead of restarting rhythm");
        }
    }
}

void crystalMotion() {
    Renderer renderer;
    auto style = appearance(Kind::Crystal, "light");
    style.background = false;
    renderer.configure(style);
    View view;
    view.count = bandCount(Kind::Crystal);
    std::vector<uint8_t> pixels(320 * 200 * 4), quiet;
    const CdFrame frame{sizeof(frame), 320, 200, 1280, pixels.size(), pixels.data(), 1};
    check(renderer.render(Kind::Crystal, view, frame), "silent crystal geometry renders");
    quiet = pixels;
    for (size_t band = 0; band < view.count; ++band) {
        view.levels.fill(0);
        view.peaks.fill(0);
        view.levels[band] = view.peaks[band] = 1;
        check(renderer.render(Kind::Crystal, view, frame), "each column can rise independently");
        const double cx = 36 + double(band % 8) * 27 + double(band / 8) * 18;
        unsigned changed = 0;
        for (int y = 0; y < 200; ++y) {
            for (int x = 0; x < 320; ++x) {
                const size_t offset = (size_t(y) * 320 + size_t(x)) * 4;
                if (std::memcmp(pixels.data() + offset, quiet.data() + offset, 4)) {
                    ++changed;
                    check(std::abs(x + .5 - cx) < 8,
                          "one frequency changes only its column, preserving neighbors and depth order");
                }
                if (x < 6 || x >= 314 || y < 6 || y >= 194) {
                    check(pixels[offset + 3] == 0, "column geometry and peaks never occupy the 6px margins");
                }
            }
        }
        check(changed > 100, "every column has a visible full-height response rather than a static picture");
    }
}

void patternMotion(std::optional<Kind> selectedKind = {}) {
    for (const auto kind : {Kind::Square, Kind::Spiral, Kind::Zigzag, Kind::Heart}) {
        if (selectedKind && kind != *selectedKind) {
            continue;
        }
        const auto& layout = pattern(kind);
        check(layout.count == bandCount(kind), "fixed layout addresses all frequency bars");
        for (size_t i = 0; i < layout.count; ++i) {
            const auto& bar = layout.bars[i];
            check(std::abs(std::hypot(bar.normal.x, bar.normal.y) - 1) < 1e-9,
                  "unit normal prevents geometry stretching");
            // Heart tips intentionally omit caps. Other heart bars use a 3px
            // cap offset with a small rounded stroke, rather than a 6px offset.
            // The spiral's narrow transverse caps are checked below with a
            // real lingering-peak frame, instead of a full-bar-width estimate.
            const double peakAllowance =
                kind == Kind::Spiral ? 0. : (bar.peaks ? (kind == Kind::Heart ? 4.1 : 6.) : 0.);
            for (const double distance :
                 {bar.centered ? -(bar.rest + bar.amplitude) : 0., bar.rest + bar.amplitude + peakAllowance}) {
                const double x = bar.origin.x + bar.normal.x * distance;
                const double y = bar.origin.y + bar.normal.y * distance;
                check(x - bar.width / 2 >= 6 && x + bar.width / 2 <= logicalWidth(kind) - 6 && y - bar.width / 2 >= 6 &&
                          y + bar.width / 2 <= 194,
                      "the complete maximum-amplitude shape and peak stay inside each outer 6px margin");
            }
        }
        Renderer renderer;
        auto style = appearance(kind, "light");
        style.background = false;
        renderer.configure(style);
        View view;
        view.count = bandCount(kind);
        const auto width = uint32_t(logicalWidth(kind));
        std::vector<uint8_t> pixels(size_t(width) * 200 * 4), quiet;
        const CdFrame frame{sizeof(frame), width, 200, width * 4, pixels.size(), pixels.data(), 1};
        check(renderer.render(kind, view, frame), "quiet pattern renders all fixed bars");
        quiet = pixels;
        for (size_t band = 0; band < view.count; ++band) {
            view.levels.fill(0);
            view.peaks.fill(0);
            view.levels[band] = view.peaks[band] = 1;
            check(renderer.render(kind, view, frame), "each new pattern bar can grow independently");
            check(pixels != quiet, "every frequency bar visibly responds rather than showing a static design image");
        }
        for (const float level : {1.f, 0.f}) {
            view.levels.fill(level);
            view.peaks.fill(1);
            check(renderer.render(kind, view, frame), "full bars and lingering peaks exercise the motion envelope");
            for (uint32_t y = 0; y < 200; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    if (x < 6 || x >= width - 6 || y < 6 || y >= 194) {
                        check(pixels[(size_t(y) * width + x) * 4 + 3] == 0,
                              "actual pixels preserve transparent outer margins");
                    }
                }
            }
        }
    }
}

struct GpuHost {
    CdServiceHostApi api{};
    cybercanvas::ComPtr<ID2D1RenderTarget> target;
    uint32_t scope = 0;
    uint64_t copies = 0, batches = 0, instances = 0;
    GpuHost();
};

GpuHost::GpuHost() {
    api.input.media.base.struct_size = sizeof(api);
    api.input.media.base.abi_version = 1;
    api.query_service = [](void*, const char* id, uint32_t version, void* result, uint32_t size) -> CdResult {
        if (version != 1 || std::strcmp(id, CD_SERVICE_RENDER_OUTPUT) || size < sizeof(CdRenderOutputApi)) {
            return CD_ERROR_UNSUPPORTED;
        }
        *static_cast<CdRenderOutputApi*>(result) = {
            sizeof(CdRenderOutputApi),
            1,
            [](void*) -> CdResult {
                return CD_OK;
            },
            [](void* context, const CdFrame*, CdRenderSession* output) -> CdResult {
                auto& host = *static_cast<GpuHost*>(context);
                *output = {sizeof(*output), 1, CD_OUTPUT_GPU, host.scope, 1, 1, 1, host.target.Get()};
                return CD_OK;
            },
            [](void* context, const CdRenderReport* report) -> CdResult {
                auto& host = *static_cast<GpuHost*>(context);
                host.copies += report->pixel_copy_bytes;
                host.batches += report->sprite_batches;
                host.instances += report->sprite_instances;
                return report->result == CD_OUTPUT_PAINTED ? CD_OK : CD_ERROR_INTERNAL;
            },
            [](void*) -> CdResult {
                return CD_OK;
            }};
        return CD_OK;
    };
}

void gpuRendering(const std::filesystem::path& output) {
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    std::ofstream report(output / "gpu.csv");
    report << "kind,height,dpr,cpu_submission_mean_ms,pixel_copy_bytes\n";
    for (const auto kind : {Kind::Bilateral, Kind::Segmented, Kind::Crystal, Kind::Square, Kind::Spiral, Kind::Zigzag,
                            Kind::Drum, Kind::Flaps, Kind::Pads, Kind::Trail, Kind::Heart}) {
        GpuHost host;
        Renderer renderer;
        const CdCreateContext create{sizeof(create), 1, pluginId(kind), "test", "", &host.api.input.media.base, &host};
        renderer.bind(create);
        cybercanvas::GpuSurface surface;
        auto view = preview(kind);
        auto rhythm = rhythmPreview(kind);
        for (const double dpi : {1., 1.5, 2.}) {
            for (const uint32_t logicalHeight : {100u, 200u}) {
                if (logicalHeight == 100 && kind != Kind::Flaps && kind != Kind::Trail && kind != Kind::Bilateral) {
                    continue;
                }
                const uint32_t width = uint32_t((uint32_t(logicalWidth(kind))) * dpi),
                               height = uint32_t(logicalHeight * dpi);
                const CdFrame frame{sizeof(frame), width, height, width * 4, 0, nullptr, dpi};
                const auto draw = [&](ID2D1RenderTarget* target, bool scope) {
                    host.target = target;
                    host.scope = scope;
                    const auto result = renderer.render(kind, view, frame, {}, &rhythm);
                    host.target.Reset();
                    return result;
                };
                renderer.configure(appearance(kind, "light"));
                check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                      "GPU-only frame initializes");
                host.copies = 0;
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < 60; ++i) {
                    view.levels[0] = float(i % 16) / 16;
                    rhythm.pulse[0] = float(i % 16) / 16;
                    rhythm.age[0] = float(i % 16) * .02f;
                    check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                          "GPU resize and animation");
                }
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 60;
                check(host.copies == 0, "GPU path never uploads a CPU main-frame texture");
                report << int(kind) << ',' << logicalHeight << ',' << dpi << ',' << ms << ',' << host.copies << '\n';
            }
        }
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 2 && argc != 3) {
            return 1;
        }
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        if (argc == 3 && std::wstring(argv[2]) == L"--zigzag-only") {
            patternMotion(Kind::Zigzag);
            rendering(output, Kind::Zigzag);
            compactLayouts(output, true);
            std::cout << "PASS: zigzag layouts, full-motion margins, themes and DPI.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--spiral-only") {
            patternMotion(Kind::Spiral);
            rendering(output, Kind::Spiral);
            std::cout << "PASS: spiral full-motion margins, themes and DPI.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--compact-only") {
            compactLayouts(output);
            std::cout << "PASS: compact layout geometry, edge padding, full-motion margins, themes and lifecycle.\n";
            return 0;
        }
        fixedBands();
        rhythmSignals();
        lifecycle();
        crystalMotion();
        patternMotion();
        rendering(output);
        compactLayouts(output);
        gpuRendering(output);
        std::cout << "PASS: fixed frequency isolation/endpoints, native FFT delivery, peaks, stale/silent stop, "
                     "pause/destruction, custom colors, all theme previews, 6px margins, DPI and GPU no-upload path.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
