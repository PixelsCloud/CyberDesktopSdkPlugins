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
#include <functional>
#include <iostream>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "plugins/music-spectrum/Instance.h"
#include "plugins/music-spectrum/Pattern.h"
#include "plugins/music-spectrum/Prism.h"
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
        if (kind == Kind::Mirror) {
            const double t = double(i) / (view.count - 1);
            const double ridge = .54 * std::exp(-std::pow((t - .16) / .10, 4));
            const double harmonics =
                .88 * std::exp(-std::pow((t - .40) / .24, 2)) * std::pow(std::max(0., std::cos(i * 2.19)), 5);
            view.levels[i] = float(std::clamp(ridge + harmonics, 0., 1.));
            view.peaks[i] = std::min(1.f, view.levels[i] + float(.22 * std::sin(t * 3.14)));
            continue;
        } else if (kind == Kind::Crystal || kind == Kind::AzureRing || kind == Kind::Topography ||
                   kind == Kind::NeonEars || kind == Kind::Prism || kind == Kind::StageLights ||
                   kind == Kind::DotWave || kind == Kind::PhotonString || kind == Kind::LightTunnel ||
                   kind == Kind::RoseCubes || kind == Kind::OrbitScore || kind == Kind::CarnivalOrb ||
                   kind == Kind::EchoPortal) {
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
    for (const auto kind : {Kind::Bilateral,   Kind::Segmented,  Kind::Crystal,      Kind::Square,    Kind::Spiral,
                            Kind::Zigzag,      Kind::Drum,       Kind::Flaps,        Kind::Pads,      Kind::Trail,
                            Kind::Heart,       Kind::AzureRing,  Kind::Topography,   Kind::Prism,     Kind::Mirror,
                            Kind::StageLights, Kind::DotWave,    Kind::PhotonString, Kind::NeonEars,  Kind::LightTunnel,
                            Kind::RoseCubes,   Kind::OrbitScore, Kind::CarnivalOrb,  Kind::EchoPortal}) {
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
    uint64_t mediaToken = 0;
    CdMediaCallback media = nullptr;
    void* mediaUser = nullptr;
    uint64_t token = 0, now = 1000, redraws = 0;
    uint32_t expectedInterval = 33;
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
            if (host.mediaToken == token) {
                host.media = nullptr;
                host.mediaUser = nullptr;
                host.mediaToken = 0;
            }
            host.audio.erase(token);
            host.timers.erase(token);
            host.status.erase(token);
        },
        [](void* context, uint32_t interval, CdTimerCallback callback, void* user, uint64_t* token) -> CdResult {
            auto& host = *static_cast<Host*>(context);
            if (interval != host.expectedInterval) {
                return CD_ERROR_ARGUMENT;
            }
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
                                                      snapshot->unix_ms = 1794542400000 + snapshot->monotonic_ms;
                                                      snapshot->theme = CD_ENV_THEME_LIGHT;
                                                      return CD_OK;
                                                  }};
        return CD_OK;
    }
    if (!std::strcmp(id, CD_SERVICE_MEDIA) && size >= sizeof(CdMediaServiceApi)) {
        *static_cast<CdMediaServiceApi*>(value) = {
            sizeof(CdMediaServiceApi), 1,
            [](void* p, const char*, CdMediaCallback cb, void* user, uint64_t* token) -> CdResult {
                auto& host = *static_cast<Host*>(p);
                host.media = cb;
                host.mediaUser = user;
                host.mediaToken = *token = ++host.token;
                return CD_OK;
            },
            nullptr, nullptr};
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

void lifecycle(std::optional<Kind> selectedKind = {}) {
    for (const auto kind : {Kind::Bilateral,   Kind::Segmented,  Kind::Crystal,      Kind::Square,    Kind::Spiral,
                            Kind::Zigzag,      Kind::Drum,       Kind::Flaps,        Kind::Pads,      Kind::Trail,
                            Kind::Heart,       Kind::AzureRing,  Kind::Topography,   Kind::Prism,     Kind::Mirror,
                            Kind::StageLights, Kind::DotWave,    Kind::PhotonString, Kind::NeonEars,  Kind::LightTunnel,
                            Kind::RoseCubes,   Kind::OrbitScore, Kind::CarnivalOrb,  Kind::EchoPortal}) {
        if (selectedKind && kind != *selectedKind) {
            continue;
        }
        Host host;
        if (kind == Kind::Prism) {
            host.expectedInterval = 22;
        }
        {
            const CdCreateContext context{
                sizeof(context), 1, pluginId(kind), "test", "", &host.api.input.media.base, &host};
            Instance instance(context);
            const uint32_t width = uint32_t(logicalWidth(kind));
            std::vector<uint8_t> pixels(size_t(width) * 200 * 4), silent;
            const CdFrame frame{sizeof(frame), width, 200, width * 4, pixels.size(), pixels.data(), 1};
            check(host.audio.size() == 1 && host.status.size() == 1 &&
                      host.timers.size() == (kind == Kind::RoseCubes ? 1u : 0u),
                  "only the ambient light wall starts a timer before audio");
            check(instance.render(frame) == CD_OK, "idle frame renders");
            silent = pixels;
            if (kind == Kind::StageLights) {
                CdSettingValue automatic{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "cycle_colors", 1};
                check(instance.applySettings(&automatic, 1) == CD_OK && instance.render(frame) == CD_OK &&
                          pixels != silent && host.timers.empty(),
                      "enabling stage colors tints an idle frame without starting a timer");
                automatic.integer = 0;
                check(instance.applySettings(&automatic, 1) == CD_OK && instance.render(frame) == CD_OK &&
                          pixels == silent,
                      "disabling stage colors restores the manual lights exactly");
            }
            if (kind == Kind::NeonEars) {
                check(host.media != nullptr, "subscribe to cover artwork");
                const std::array<uint8_t, 4> red{255, 0, 0, 255};
                CdMediaInfo media{sizeof(CdMediaInfo)};
                media.source_id = "album";
                media.title = "test";
                media.cover_generation = 1;
                media.cover_width = media.cover_height = 1;
                media.cover_stride = 4;
                media.cover_rgba = red.data();
                host.media(host.mediaUser, &media);
                check(instance.render(frame) == CD_OK && pixels[(100 * width + width / 2) * 4] > 245 &&
                          pixels[(100 * width + width / 2) * 4 + 2] < 10,
                      "use live RGBA artwork in the central disc");
                media.source_id = "";
                host.media(host.mediaUser, &media);
                check(instance.render(frame) == CD_OK && pixels == silent,
                      "restore the fallback artwork at session end");
            }
            if (kind == Kind::Prism) {
                check(host.media != nullptr, "prism watches the active media session");
                CdMediaInfo info{sizeof(CdMediaInfo)};
                info.source_id = "test";
                info.title = "Night Drive";
                info.artist = "Test artist";
                info.duration_seconds = 200;
                info.position_seconds = 65;
                host.media(host.mediaUser, &info);
                check(instance.render(frame) == CD_OK && pixels != silent, "media caption appears without FFT");
                info.source_id = "";
                host.media(host.mediaUser, &info);
                check(instance.render(frame) == CD_OK && pixels == silent, "ending the session clears the caption");
            }
            for (int i = 0; i < 12; ++i) {
                host.step(.7f, isRhythm(kind) ? 6 : 0);
                check(instance.render(frame) == CD_OK, "native FFT callback sampleRate=0 drives both views");
            }
            check(pixels != silent, "first frequency produces a visible bar/segment change");
            if (kind == Kind::Prism) {
                const auto scaled = pixels;
                const auto timers = host.timers.size();
                CdSettingValue beatScale{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "beat_scale", 0};
                check(instance.applySettings(&beatScale, 1) == CD_OK && instance.render(frame) == CD_OK &&
                          pixels != scaled && host.timers.size() == timers && host.audio.size() == 1,
                      "switching off beat scaling restores fixed discs without changing the audio lifecycle");
                beatScale.integer = 1;
                check(instance.applySettings(&beatScale, 1) == CD_OK && instance.render(frame) == CD_OK &&
                          pixels == scaled,
                      "beat scaling can be switched on again without advancing playback");
            }
            for (int i = 0; i < 180; ++i) {
                host.step(0, -1, false);
                instance.render(frame);
            }
            check(host.timers.size() == (kind == Kind::RoseCubes ? 1u : 0u),
                  "only the ambient light wall continues after audio ends");
            const auto redraws = host.redraws;
            for (int i = 0; i < 30; ++i) {
                host.step(0);
            }
            if (kind == Kind::RoseCubes) {
                const auto prior = pixels;
                check(instance.render(frame) == CD_OK && pixels != prior && host.timers.size() == 1,
                      "ambient choreography moves in silence");
            } else {
                check(host.redraws == redraws && host.timers.empty(), "silence stops animation and redraws");
            }
            host.step(.8f, 62);
            check(!host.timers.empty(), "last frequency wakes after silence");
            instance.render(frame);
            instance.setPaused(true);
            check(!host.media && host.audio.empty() && host.status.empty() && host.timers.empty(),
                  "hide releases every subscription");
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
            if (kind == Kind::AzureRing || kind == Kind::Topography) {
                const auto randomColors = pixels;
                const CdSettingValue manual{sizeof(manual), CD_SETTING_TOGGLE, "random_palette", 0};
                check(instance.applySettings(&manual, 1) == CD_OK && instance.render(frame) == CD_OK &&
                          pixels != randomColors,
                      "switching from random to custom colors updates the live instance");
            }
            const auto earlier = pixels;
            const CdSettingValue custom{sizeof(custom), CD_SETTING_COLOR, "accent", 0xD77CB6FF};
            check(instance.applySettings(&custom, 1) == CD_OK && instance.render(frame) == CD_OK,
                  "custom colors apply to the live instance");
            if (kind == Kind::OrbitScore) {
                check(pixels == earlier, "the monochrome score stays on black under palette overrides");
            } else {
                check(instance.settings.at("accent").integer == 0xD77CB6FF && pixels != earlier,
                      "custom palette is preserved");
            }
        }
        check(host.audio.empty() && host.status.empty() && host.timers.empty(),
              "destroy releases callbacks before unload");
    }
}

void mirrorMotion() {
    Renderer renderer;
    renderer.configure(appearance(Kind::Mirror, "dark"), {}, false);
    std::vector<uint8_t> pixels(320 * 200 * 4);
    const CdFrame frame{sizeof(frame), 320, 200, 320 * 4, pixels.size(), pixels.data(), 1};
    auto view = preview(Kind::Mirror);
    view.levels.fill(.65f);
    view.peaks.fill(.68f);
    check(renderer.render(Kind::Mirror, view, frame), "render fixed mirror spectrum");
    const auto first = pixels;
    view.motionSeconds = .32;
    check(renderer.render(Kind::Mirror, view, frame), "animate mirror with a fixed palette");
    const auto changed = [&](int y0, int y1) {
        unsigned count = 0;
        for (int y = y0; y < y1; ++y) {
            for (int x = 25; x < 295; ++x) {
                const auto index = (y * 320 + x) * 4;
                count += std::abs(int(first[index + 1]) - int(pixels[index + 1])) > 6;
            }
        }
        return count;
    };
    check(changed(67, 89) > 30, "free-flying sparks move above a sustained spectrum");
    check(changed(128, 152) > 30, "water ripples move below a sustained spectrum");
}

void stageColorCycle() {
    Renderer renderer;
    auto style = appearance(Kind::StageLights, "light");
    style.background = style.shadow = false;
    renderer.configure(style);
    auto view = preview(Kind::StageLights);
    view.cycleStageColors = true;
    const auto rhythm = rhythmPreview(Kind::StageLights);
    std::vector<uint8_t> pixels(320 * 200 * 4);
    const CdFrame frame{sizeof(frame), 320, 200, 1280, pixels.size(), pixels.data(), 1};
    for (double seconds : {20., 50.}) {
        view.motionSeconds = seconds;
        check(renderer.render(Kind::StageLights, view, frame, {}, &rhythm), "render the stage color cycle");
        std::array<unsigned, 3> samples{};
        for (int y = 12; y < 190; ++y) {
            for (int x = 12; x < 308; ++x) {
                const auto* pixel = &pixels[(320 * y + x) * 4];
                if (pixel[3] < 16) {
                    continue;
                }
                const bool green = pixel[1] > std::max(pixel[0], pixel[2]);
                const bool magenta = pixel[1] < std::min(pixel[0], pixel[2]);
                check(seconds == 20. ? green : magenta, "every lit stage pixel follows the shared hue");
                ++samples[y >= 157 ? 2 : x >= 160 ? 1 : 0];
            }
        }
        check(samples[0] && samples[1] && samples[2], "both banks and their floor reflections are visible");
    }
}

void stageFormations(const std::filesystem::path& output) {
    Renderer renderer;
    auto style = appearance(Kind::StageLights, "dark");
    style.background = style.shadow = false;
    renderer.configure(style);
    auto view = preview(Kind::StageLights);
    auto rhythm = rhythmPreview(Kind::StageLights);
    std::vector<uint8_t> pixels(320 * 200 * 4);
    const CdFrame frame{sizeof(frame), 320, 200, 1280, pixels.size(), pixels.data(), 1};
    const auto captureMask = [&pixels] {
        std::vector<uint8_t> mask;
        for (int y = 12; y < 153; ++y) {
            for (int x = 12; x < 308; ++x) {
                mask.push_back(pixels[(320 * y + x) * 4 + 3] >= 40);
            }
        }
        return mask;
    };
    const auto difference = [](const auto& a, const auto& b) {
        return std::inner_product(a.begin(), a.end(), b.begin(), 0, std::plus{}, std::not_equal_to{});
    };
    std::vector<std::vector<uint8_t>> silhouettes;
    for (int cue = 0; cue < 32; ++cue) {
        rhythm.stagePhase = cue + .25;
        view.motionSeconds = .65;
        check(renderer.render(Kind::StageLights, view, frame, {}, &rhythm), "render each settled stage formation");
        auto mask = captureMask();
        check(std::count(mask.begin(), mask.end(), 1) > 150, "each formation lights a visible part of the stage");
        for (const auto& earlier : silhouettes) {
            check(difference(mask, earlier) > 150, "each settled stage formation has a distinct silhouette");
        }
        if (cue < 2) {
            view.motionSeconds = 3.4;
            check(renderer.render(Kind::StageLights, view, frame, {}, &rhythm), "render the sweep inside a held cue");
            check(difference(mask, captureMask()) > 1500, "a held silhouette sweeps with the same audio levels");

            const std::string name = cue == 0 ? "stage-heart" : "stage-butterfly";
            style.background = true;
            renderer.configure(style);
            check(renderer.render(Kind::StageLights, view, frame, {}, &rhythm), "render beams crossing the stage");
            check(renderer.save((output / (name + "-sweep.png")).wstring(), frame), "save the held cue sweep");
            view.motionSeconds = .65;
            check(renderer.render(Kind::StageLights, view, frame, {}, &rhythm), "render formation on its stage");
            check(renderer.save((output / (name + ".png")).wstring(), frame), "save hero formation preview");
            style.background = false;
            renderer.configure(style);
        }
        silhouettes.push_back(std::move(mask));
    }
    std::cout << "Verified " << silhouettes.size() << " different stage formations.\n";
}

void rendering(const std::filesystem::path& output, std::optional<Kind> selectedKind = {}) {
    if (!selectedKind || *selectedKind == Kind::StageLights) {
        stageColorCycle();
    }
    std::ofstream timing(output / "cpu.csv");
    timing << "kind,width,height,dpr,cpu_offscreen_mean_ms\n";
    for (const auto kind : {Kind::Bilateral,   Kind::Segmented,  Kind::Crystal,      Kind::Square,    Kind::Spiral,
                            Kind::Zigzag,      Kind::Drum,       Kind::Flaps,        Kind::Pads,      Kind::Trail,
                            Kind::Heart,       Kind::AzureRing,  Kind::Topography,   Kind::Prism,     Kind::Mirror,
                            Kind::StageLights, Kind::DotWave,    Kind::PhotonString, Kind::NeonEars,  Kind::LightTunnel,
                            Kind::RoseCubes,   Kind::OrbitScore, Kind::CarnivalOrb,  Kind::EchoPortal}) {
        if (selectedKind && kind != *selectedKind) {
            continue;
        }
        Renderer renderer;
        auto view = preview(kind);
        const auto rhythm = rhythmPreview(kind);
        const auto name = packageFolder(kind);
        if (kind == Kind::OrbitScore) {
            for (int tick = 0; tick < 132; ++tick) {
                std::array<float, 63> bands{};
                if (tick % 7 == 0 || tick == 131) {
                    bands[8 + (tick / 7 * 5) % 15] = .72f;
                    bands[29 + (tick / 7 * 3) % 23] = .85f;
                }
                renderer.advanceOrbitScore(bands, 1. / 30., 1.8);
            }
        }
        if (kind == Kind::LightTunnel) {
            view.motionSeconds = 17.;
        }
        for (const auto [cell, dpi] : {std::pair{72, 1.}, std::pair{80, 1.}, std::pair{88, 1.5}, std::pair{80, 2.}}) {
            const uint32_t width = uint32_t(std::lround((logicalWidth(kind) / 80) * cell * dpi));
            const uint32_t height = uint32_t(std::lround(2 * cell * 1.25 * dpi));
            std::vector<uint8_t> pixels(size_t(width) * height * 4), previous;
            const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
            for (const char* theme : {"light", "dark", "color"}) {
                renderer.configure(appearance(kind, theme));
                if ((kind == Kind::PhotonString || kind == Kind::NeonEars) && cell == 80 && dpi == 1.) {
                    for (int tick = 0; tick < 27; ++tick) {
                        view.motionSeconds = tick / 30.;
                        check(renderer.render(kind, view, frame, {}, &rhythm), "warm up edge sparks for the thumbnail");
                    }
                }
                const PrismCaption demo{L"RONALD JENKEES", L"NECRO ZAROK", L"0:59"};
                check(renderer.render(kind, view, frame, {}, &rhythm, 0, kind == Kind::Prism ? &demo : nullptr),
                      "actual render at supported grid/DPI/theme");
                check(previous.empty() || (kind == Kind::OrbitScore ? pixels == previous : pixels != previous),
                      "theme previews match the intended palette");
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

void wideLayouts(const std::filesystem::path& output, Kind kind) {
    Host host;
    const CdCreateContext create{sizeof(create), 1, pluginId(kind), "test", "", &host.api.input.media.base, &host};
    Instance instance(create);
    for (int i = 0; i < 8; ++i) {
        host.step(.8f, 6);
    }
    const auto watches = host.audio.size(), timers = host.timers.size();
    for (unsigned columns : {4u, 6u, 8u, 4u}) {
        const bool proportional = kind == Kind::PhotonString || kind == Kind::RoseCubes || kind == Kind::LightTunnel ||
                                  kind == Kind::StageLights;
        const unsigned rows = proportional ? columns / 2 : 2;
        const unsigned width = columns * 80, height = rows * 100;
        CdLayout layout{};
        layout.struct_size = sizeof(layout);
        layout.cell_count = columns * rows;
        layout.logical_width = width;
        layout.logical_height = height;
        layout.safe_content = {6, 6, double(width - 12), double(height - 12)};
        instance.layoutChanged(layout);
        std::vector<uint8_t> pixels(size_t(width) * height * 4);
        CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), 1};
        check(instance.render(frame) == CD_OK && watches == host.audio.size() && timers == host.timers.size(),
              "switch rectangle without restarting FFT");
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                if (x < 6 || x >= width - 6 || y < 6 || y >= height - 6) {
                    check(pixels[(size_t(y) * width + x) * 4 + 3] < 128,
                          "outer padding contains at most a light shadow");
                }
            }
        }
        const auto hasInk = [&](unsigned left, unsigned right) {
            for (unsigned y = 12; y < height - 12; ++y) {
                for (unsigned x = left; x < right; ++x) {
                    const auto offset = (size_t(y) * width + x) * 4;
                    if (std::max({pixels[offset], pixels[offset + 1], pixels[offset + 2]}) > 32) {
                        return true;
                    }
                }
            }
            return false;
        };
        check(hasInk(10, width / 8) && hasInk(width - width / 8, width - 10),
              "light reaches both outer regions of the selected footprint");
        Renderer renderer;
        renderer.configure(appearance(kind, "light"));
        const auto rhythm = rhythmPreview(kind);
        check(renderer.render(kind, preview(kind), frame, {}, &rhythm, rows, nullptr, columns * rows),
              "wide production preview");
        const auto filename =
            std::string(packageFolder(kind)) + "-" + std::to_string(columns) + "x" + std::to_string(rows) + ".png";
        check(renderer.save((output / filename).wstring(), frame), "export wide production preview");
    }
}

void gpuRendering(const std::filesystem::path& output, std::optional<Kind> selectedKind = {}) {
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    std::ofstream report(output / "gpu.csv");
    report << "kind,width,height,dpr,cpu_submission_mean_ms,pixel_copy_bytes\n";
    for (const auto kind : {Kind::Bilateral,   Kind::Segmented,  Kind::Crystal,      Kind::Square,    Kind::Spiral,
                            Kind::Zigzag,      Kind::Drum,       Kind::Flaps,        Kind::Pads,      Kind::Trail,
                            Kind::Heart,       Kind::AzureRing,  Kind::Topography,   Kind::Prism,     Kind::Mirror,
                            Kind::StageLights, Kind::DotWave,    Kind::PhotonString, Kind::NeonEars,  Kind::LightTunnel,
                            Kind::RoseCubes,   Kind::OrbitScore, Kind::CarnivalOrb,  Kind::EchoPortal}) {
        if (selectedKind && kind != *selectedKind) {
            continue;
        }
        GpuHost host;
        Renderer renderer;
        const CdCreateContext create{sizeof(create), 1, pluginId(kind), "test", "", &host.api.input.media.base, &host};
        renderer.bind(create);
        cybercanvas::GpuSurface surface;
        auto view = preview(kind);
        auto rhythm = rhythmPreview(kind);
        std::vector<std::pair<unsigned, unsigned>> sizes{{unsigned(logicalWidth(kind)), 200}};
        if (kind == Kind::Mirror || kind == Kind::DotWave) {
            sizes.insert(sizes.end(), {{480, 200}, {640, 200}});
        } else if (kind == Kind::StageLights) {
            view.cycleStageColors = true;
            sizes.insert(sizes.end(), {{480, 300}, {640, 400}});
        } else if (kind == Kind::Prism) {
            view.scalePrismToBeat = true;
        } else if (kind == Kind::LightTunnel || kind == Kind::PhotonString || kind == Kind::RoseCubes) {
            sizes.insert(sizes.end(), {{480, 300}, {640, 400}});
        } else if (kind == Kind::Topography) {
            sizes.insert(sizes.end(), {{320, 300}, {320, 400}});
        } else if (kind == Kind::Flaps || kind == Kind::Trail || kind == Kind::Zigzag || kind == Kind::Bilateral) {
            sizes.emplace_back(unsigned(logicalWidth(kind)), 100);
        }
        for (const double dpi : {1., 1.5, 2.}) {
            for (const auto& [logicalWidth, logicalHeight] : sizes) {
                const uint32_t width = uint32_t(logicalWidth * dpi), height = uint32_t(logicalHeight * dpi);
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
                    if (kind == Kind::PhotonString || kind == Kind::NeonEars || kind == Kind::RoseCubes ||
                        kind == Kind::CarnivalOrb || kind == Kind::EchoPortal) {
                        view.motionSeconds += 1. / 30.;
                    }
                    view.levels[0] = float(i % 16) / 16;
                    if (kind == Kind::OrbitScore) {
                        renderer.advanceOrbitScore(std::span(view.levels).first(63), 1. / 30., 1.8);
                    }
                    rhythm.pulse[0] = float(i % 16) / 16;
                    rhythm.age[0] = float(i % 16) * .02f;
                    if (kind == Kind::LightTunnel) {
                        // Include all four cues and the blended frames on both GPU layouts.
                        view.motionSeconds = i * .89;
                    } else if (kind == Kind::StageLights) {
                        view.motionSeconds += 1. / 30.;
                    }
                    check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                          "GPU resize and animation");
                }
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 60;
                check(host.copies == 0, "GPU path never uploads a CPU main-frame texture");
                report << int(kind) << ',' << logicalWidth << ',' << logicalHeight << ',' << dpi << ',' << ms << ','
                       << host.copies << '\n';
            }
        }
    }
}

// Replay a short recording of the host's 63-band input through the production
// mapping and renderer, independently of the user's active playback device.
void spectrumReplay(Kind kind, const std::filesystem::path& output, const std::filesystem::path& input, unsigned rows,
                    PrismCaption caption = {}, unsigned start = 0) {
    std::ifstream stream(input);
    check(stream.good(), "open spectrum recording");
    Renderer renderer;
    renderer.configure(appearance(kind, "dark"));
    Rhythm rhythm(kind);
    widgetplugin::Spectrum spectrum;
    const unsigned height = 150 * rows;
    std::vector<uint8_t> pixels(480 * height * 4);
    const CdFrame frame{sizeof(frame), 480, height, 480 * 4, pixels.size(), pixels.data(), 1.5};
    std::filesystem::create_directories(output / "frames");
    double tunnelSeconds = 0.;
    const bool fullRecording = kind == Kind::StageLights || kind == Kind::DotWave || kind == Kind::NeonEars ||
                               kind == Kind::LightTunnel || kind == Kind::RoseCubes || kind == Kind::OrbitScore ||
                               kind == Kind::CarnivalOrb || kind == Kind::EchoPortal;
    for (unsigned tick = 0; fullRecording || tick < 150; ++tick) {
        if (fullRecording && (stream >> std::ws).eof()) {
            check(tick > 0, "empty spectrum recording");
            break;
        }
        std::array<float, 63> bands;
        for (auto& band : bands) {
            check(bool(stream >> band), "incomplete spectrum recording");
        }
        if (isRhythm(kind)) {
            rhythm.feed(bands, 48000);
            rhythm.advance(1. / 30, false, 1.8, 170);
        } else {
            spectrum.feed(bands.data(), uint32_t(bands.size()));
            spectrum.advance(1.f / 30, false, 1.8, 170);
        }
        auto view = spectrumView(kind, isRhythm(kind) ? rhythm.spectrum() : spectrum);
        view.motionSeconds = tick / 30.;
        if (kind == Kind::LightTunnel) {
            if (rhythm.active()) {
                tunnelSeconds += (1. + 1.8 * rhythm.frame().pulse[0]) / 30.;
            }
            view.motionSeconds = tunnelSeconds;
        }
        if (kind == Kind::OrbitScore) {
            renderer.advanceOrbitScore(bands, 1. / 30., 1.8);
        }
        if (kind == Kind::DotWave) {
            renderer.advanceDotWave(view, 1. / 30);
        }
        if (!caption.title.empty()) {
            const auto second = start + tick / 30;
            caption.elapsed =
                std::to_wstring(second / 60) + (second % 60 < 10 ? L":0" : L":") + std::to_wstring(second % 60);
        }
        check(renderer.render(kind, view, frame, {}, &rhythm.frame(), rows, &caption), "render spectrum recording");
        check(renderer.save((output / "frames" / (std::to_string(1000 + tick) + ".png")).wstring(), frame),
              "save replay frame");
    }
}

void topographyLayouts() {
    Renderer renderer;
    const auto kind = Kind::Topography;
    auto style = appearance(kind, "dark");
    style.background = false;
    style.shadow = false;
    renderer.configure(style);
    auto view = preview(kind);
    const auto rhythm = rhythmPreview(kind);
    for (const unsigned rows : {2u, 3u, 4u, 2u}) {
        const unsigned width = 320, height = rows * 100;
        std::vector<uint8_t> pixels(width * height * 4);
        const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), 1};
        check(renderer.render(kind, view, frame, {}, &rhythm, rows), "resize terrain on the same instance");
        unsigned first = height, last = 0;
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                const auto alpha = pixels[(y * width + x) * 4 + 3];
                if (alpha > 30) {
                    first = std::min(first, y);
                    last = std::max(last, y);
                }
                if (x < 6 || y < 6 || x >= width - 6 || y >= height - 6) {
                    check(alpha == 0, "terrain respects all four grid margins");
                }
            }
        }
        check(first < last && last - first > height * .6, "taller layouts extend visible terrain in depth");
        const auto previous = pixels;
        view.motionSeconds += .8;
        check(renderer.render(kind, view, frame, {}, &rhythm, rows) && pixels != previous,
              "ridges travel between beats even under sustained input");
    }
}

void topographyOnsets() {
    topographyLayouts();
    for (const size_t band : {6u, 30u, 55u}) {
        Rhythm rhythm(Kind::Topography);
        std::array<float, 63> samples{};
        samples[band] = .8f;
        for (int tick = 0; tick < 20; ++tick) {
            rhythm.feed(samples, 48000);
            rhythm.advance(1. / 30, false, 1.8);
        }
        const auto view = spectrumView(Kind::Topography, rhythm.spectrum());
        check(view.levels[band] > .1f, "sustained tone continues to displace terrain");
        check(rhythm.frame().count == (band == 55 ? 0u : 1u), "one expanding wave per low or mid onset");
        if (rhythm.frame().count) {
            check(rhythm.frame().marks[0].age > .5f, "sustained tone does not restart an outgoing wave");
        }
        for (int tick = 0; tick < 120; ++tick) {
            rhythm.advance(1. / 30, true, 1.8);
        }
        check(!rhythm.active() && rhythm.frame().count == 0, "wave expires after audio stops");
    }
}

void prismTransients() {
    Rhythm rhythm(Kind::Prism);
    std::array<float, 63> kick{}, silence{};
    kick[9] = .7f;
    rhythm.feed(kick, 0);
    rhythm.feed(silence, 0);
    check(rhythm.advance(.022, false, 1.8), "a kick survives the quiet callback before the next draw");
    const auto attack = spectrumView(Kind::Prism, rhythm.spectrum());
    const auto strongest = std::max_element(attack.levels.begin(), attack.levels.end());
    check(attack.count == kPrismSpectrumBars && *strongest > .7f &&
              std::abs(double(strongest - attack.levels.begin()) * 62 / (attack.count - 1) - 9) < 1,
          "128 outer bars preserve the position and strength of a real bass band");
    check(rhythm.frame().hits[0] == 1 && rhythm.frame().pulse[0] > 0 && rhythm.frame().hits[1] == 0 &&
              rhythm.frame().hits[2] == 0,
          "the kick accents bass without triggering the mid or treble zones");
    const auto bar = size_t(strongest - attack.levels.begin());
    rhythm.advance(.022, false, 1.8);
    const auto fall = spectrumView(Kind::Prism, rhythm.spectrum());
    check(fall.levels[bar] > 0 && fall.levels[bar] < attack.levels[bar], "bars release immediately and continuously");
    for (int tick = 0; tick < 9; ++tick) {
        rhythm.advance(.022, false, 1.8);
    }
    const auto gap = spectrumView(Kind::Prism, rhythm.spectrum());
    check(gap.levels[bar] < .10f && rhythm.frame().hits[0] == 1, "the next beat has visible room after a short gap");
    rhythm.feed(kick, 0);
    rhythm.advance(.022, false, 1.8);
    check(rhythm.frame().hits[0] == 2, "the second real kick produces a distinct onset");
}

void prismBeatScale(const std::filesystem::path& output) {
    Renderer renderer;
    auto style = appearance(Kind::Prism, "dark");
    style.background = false;
    renderer.configure(style);
    auto view = preview(Kind::Prism);
    view.levels.fill(0);
    view.peaks.fill(0);
    const PrismCaption caption{L"Test artist", L"Night Drive", L"1:05"};
    for (const double dpi : {1., 1.5, 2.}) {
        const auto width = uint32_t(320 * dpi), height = uint32_t(200 * dpi);
        std::vector<uint8_t> pixels(size_t(width) * height * 4);
        const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
        const auto render = [&](const RhythmFrame& rhythm, bool scale) {
            view.scalePrismToBeat = scale;
            check(renderer.render(Kind::Prism, view, frame, {}, &rhythm, 2, &caption, 8), "render prism beat scaling");
        };
        RhythmFrame rhythm;
        render(rhythm, false);
        const auto idle = pixels;
        render(rhythm, true);
        check(pixels == idle, "beat scaling is at its resting size in silence");
        rhythm.pulse = {1, .9f, .8f};
        render(rhythm, false);
        const auto fixed = pixels;
        if (dpi == 1.) {
            check(renderer.save((output / "beat-scale-fixed.png").wstring(), frame), "save fixed beat preview");
        }
        render(rhythm, true);
        check(pixels != fixed, "beat scaling visibly changes the prisms at the same rhythm phase");
        const auto inset = uint32_t(6 * dpi);
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                if (x < inset || x >= width - inset || y < inset || y >= height - inset) {
                    check(pixels[(size_t(y) * width + x) * 4 + 3] == 0, "beat scaling respects the six-pixel margin");
                }
            }
        }
        if (dpi == 1.) {
            check(renderer.save((output / "beat-scale-active.png").wstring(), frame), "save pulsing beat preview");
        }
    }
}

void circularSpectrumSeam() {
    widgetplugin::Spectrum spectrum;
    for (size_t i = 0; i < spectrum.count; ++i) {
        spectrum.level[i] = float(i) / (spectrum.count - 1);
        spectrum.peak[i] = .25f + .75f * spectrum.level[i];
    }
    const auto view = spectrumView(Kind::Prism, spectrum);
    for (const size_t count : {40u, 48u, 60u, 128u}) {
        for (const bool peaks : {false, true}) {
            const auto sample = [&](size_t i) {
                return circularViewSample(view, i, count, peaks);
            };
            const auto start = spectrum.circularSample(0, count, peaks);
            check(sample(0) == sample(count - 1) && spectrum.circularSample(count - 1, count, peaks) == start,
                  "first and last columns and peak markers meet even with opposite FFT endpoints");
            const auto crest = count - (count + 7) / 8 - 1;
            check(sample(crest) >= .99 && spectrum.circularSample(crest, count, peaks) >= .99,
                  "the primary angular arc still reaches the highest frequency");
            for (size_t i = crest + 1; i < count; ++i) {
                check(sample(i) <= sample(i - 1) && sample(i - 1) - sample(i) <= .30,
                      "the return arc interpolates throughout the join");
            }
        }
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 4 && std::wstring(argv[2]) == L"--score-replay") {
            spectrumReplay(Kind::OrbitScore, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--rose-replay") {
            spectrumReplay(Kind::RoseCubes, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--portal-replay") {
            spectrumReplay(Kind::EchoPortal, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--carnival-replay") {
            spectrumReplay(Kind::CarnivalOrb, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--tunnel-replay") {
            spectrumReplay(Kind::LightTunnel, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--neon-replay") {
            spectrumReplay(Kind::NeonEars, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 &&
            (std::wstring(argv[2]) == L"--stage-replay" || std::wstring(argv[2]) == L"--dot-wave-replay")) {
            spectrumReplay(std::wstring(argv[2]) == L"--stage-replay" ? Kind::StageLights : Kind::DotWave, argv[1],
                           argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--photon-replay") {
            spectrumReplay(Kind::PhotonString, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--mirror-replay") {
            spectrumReplay(Kind::Mirror, argv[1], argv[3], 2);
            return 0;
        }
        if (argc == 7 && std::wstring(argv[2]) == L"--prism-replay") {
            spectrumReplay(Kind::Prism, argv[1], argv[3], 2, {argv[4], argv[5], {}}, std::stoul(argv[6]));
            return 0;
        }
        if ((argc == 4 && (std::wstring(argv[2]) == L"--azure-replay" || std::wstring(argv[2]) == L"--prism-replay")) ||
            ((argc == 4 || argc == 5) && std::wstring(argv[2]) == L"--topography-replay")) {
            unsigned rows = 2;
            if (argc == 5) {
                const std::wstring value(argv[4]);
                check(value == L"2" || value == L"3" || value == L"4", "expected two, three or four grid rows");
                rows = unsigned(value[0] - L'0');
            }
            const auto replayKind = std::wstring(argv[2]) == L"--prism-replay"   ? Kind::Prism
                                    : std::wstring(argv[2]) == L"--azure-replay" ? Kind::AzureRing
                                                                                 : Kind::Topography;
            spectrumReplay(replayKind, argv[1], argv[3], rows);
            return 0;
        }
        if (argc != 2 && argc != 3) {
            return 1;
        }
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        if (argc == 3 && std::wstring(argv[2]) == L"--score-only") {
            lifecycle(Kind::OrbitScore);
            rendering(output, Kind::OrbitScore);
            gpuRendering(output, Kind::OrbitScore);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--rose-only") {
            lifecycle(Kind::RoseCubes);
            rendering(output, Kind::RoseCubes);
            gpuRendering(output, Kind::RoseCubes);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--neon-only") {
            lifecycle(Kind::NeonEars);
            rendering(output, Kind::NeonEars);
            gpuRendering(output, Kind::NeonEars);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--proportional-layouts") {
            for (Kind kind : {Kind::PhotonString, Kind::RoseCubes, Kind::LightTunnel}) {
                const auto path = output / packageFolder(kind);
                std::filesystem::create_directories(path);
                wideLayouts(path, kind);
                gpuRendering(path, kind);
            }
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--wide-layouts") {
            for (Kind kind : {Kind::Mirror, Kind::DotWave, Kind::StageLights}) {
                const auto path = output / packageFolder(kind);
                std::filesystem::create_directories(path);
                wideLayouts(path, kind);
                gpuRendering(path, kind);
            }
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--stage-formations") {
            stageFormations(output);
            return 0;
        }
        if (argc == 3 && (std::wstring(argv[2]) == L"--stage-only" || std::wstring(argv[2]) == L"--dot-wave-only")) {
            const auto kind = std::wstring(argv[2]) == L"--stage-only" ? Kind::StageLights : Kind::DotWave;
            lifecycle(kind);
            rendering(output, kind);
            if (kind == Kind::StageLights) {
                wideLayouts(output, kind);
            }
            gpuRendering(output, kind);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--portal-only") {
            lifecycle(Kind::EchoPortal);
            rendering(output, Kind::EchoPortal);
            gpuRendering(output, Kind::EchoPortal);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--carnival-only") {
            lifecycle(Kind::CarnivalOrb);
            rendering(output, Kind::CarnivalOrb);
            gpuRendering(output, Kind::CarnivalOrb);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--tunnel-only") {
            lifecycle(Kind::LightTunnel);
            rendering(output, Kind::LightTunnel);
            gpuRendering(output, Kind::LightTunnel);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--photon-only") {
            fixedBands();
            lifecycle(Kind::PhotonString);
            rendering(output, Kind::PhotonString);
            gpuRendering(output, Kind::PhotonString);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--mirror-only") {
            fixedBands();
            mirrorMotion();
            lifecycle(Kind::Mirror);
            rendering(output, Kind::Mirror);
            gpuRendering(output, Kind::Mirror);
            return 0;
        }
        if (argc == 3 && (std::wstring(argv[2]) == L"--prism-only" || std::wstring(argv[2]) == L"--azure-only" ||
                          std::wstring(argv[2]) == L"--topography-only")) {
            const auto selected = std::wstring(argv[2]) == L"--prism-only"   ? Kind::Prism
                                  : std::wstring(argv[2]) == L"--azure-only" ? Kind::AzureRing
                                                                             : Kind::Topography;
            if (selected == Kind::Topography) {
                topographyOnsets();
            }
            if (selected == Kind::Prism) {
                prismTransients();
                prismBeatScale(output);
            }
            if (selected == Kind::Prism || selected == Kind::AzureRing) {
                circularSpectrumSeam();
            }
            fixedBands();
            lifecycle(selected);
            rendering(output, selected);
            gpuRendering(output, selected);
            return 0;
        }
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
        topographyOnsets();
        prismTransients();
        circularSpectrumSeam();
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
