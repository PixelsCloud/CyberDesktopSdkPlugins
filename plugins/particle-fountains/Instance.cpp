#include "plugins/particle-fountains/Instance.h"

#include <sdk/Appearance.h>
#include <sdk/Environment.h>
#include <sdk/Update.h>
#include <sdk/cpp/Background.h>
#include <sdk/cpp/Services.h>
#include <sdk/services/DataServices.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <random>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "plugins/beat-machine/AudioMotion.h"
#include "plugins/particle-fountains/AudioResponse.h"
#include "plugins/particle-fountains/Model.h"
#include "plugins/particle-fountains/Renderer.h"

namespace fountains {
namespace {
uint32_t initialSeed() {
    static std::atomic<uint32_t> sequence{0};
    uint32_t seed = uint32_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^
                    sequence.fetch_add(0x9E3779B9u, std::memory_order_relaxed);
    try {
        seed ^= std::random_device{}();
    } catch (const std::exception&) {
        // The clock and sequence still diversify instances when OS entropy is unavailable.
    }
    return seed ? seed : 1;
}

cdsdk::Settings defaultSettings(Kind kind) {
    auto result =
        cdsdk::modernSettings({{"particle_count",
                                CD_SETTING_INTEGER,
                                baseParticleCount(kind),
                                0,
                                {},
                                400,
                                double(maximumBaseParticles(kind))},
                               {"particle_density", CD_SETTING_NUMBER, 0, 1.5, {}, 1, 3},
                               {"particle_radius", CD_SETTING_NUMBER, 0, defaultParticleRadius(kind), {}, .35, 2.4},
                               {"motion_speed", CD_SETTING_NUMBER, 0, 1, {}, .5, 3},
                               {"music_reactive", CD_SETTING_TOGGLE, 1},
                               {"choreography", CD_SETTING_TOGGLE, 1},
                               {"random_choreography", CD_SETTING_TOGGLE, 1},
                               {"choreography_speed", CD_SETTING_NUMBER, 0, 1, {}, .5, 2},
                               {"beat_sync", CD_SETTING_TOGGLE, 1},
                               {"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
                               {"reduced_motion", CD_SETTING_TOGGLE, 0},
                               {"tonal_particles", CD_SETTING_TOGGLE, 1}});
    result.define({{"colored_lights", CD_SETTING_TOGGLE, 1},
                   {"lighting_mode", CD_SETTING_CHOICE, 0, 0, "streams", 0, 0, {"streams", "whole"}}});
    result.define({{"show_background", CD_SETTING_TOGGLE, 0}, {"show_shadow", CD_SETTING_TOGGLE, 0}});
    if (kind == Kind::Spectrum) {
        result.define({{"colored_lights", CD_SETTING_TOGGLE, 0},
                       {"choreography", CD_SETTING_TOGGLE, 0},
                       {"random_choreography", CD_SETTING_TOGGLE, 0}});
    }
    return result;
}

Configuration configuration(const cdsdk::Settings& settings, uint32_t seed, uint32_t columns) {
    Configuration result;
    result.count =
        uint32_t(std::lround(double(settings.at("particle_count").integer) * settings.at("particle_density").number));
    result.radius = float(settings.at("particle_radius").number);
    result.speed = float(settings.at("motion_speed").number);
    result.musicReactive = uint32_t(settings.at("music_reactive").integer);
    result.choreography = uint32_t(settings.at("choreography").integer);
    result.choreographySpeed = float(settings.at("choreography_speed").number);
    result.beatSync = uint32_t(settings.at("beat_sync").integer);
    result.randomChoreography = uint32_t(settings.at("random_choreography").integer);
    result.choreographySeed = seed;
    result.spectrumColumns = columns;
    return result;
}
}  // namespace

struct Instance::Impl {
    CdCreateContext context;
    cdsdk::Settings& settings;
    Kind kind;
    uint32_t columns = 63;
    uint32_t choreographySeed = initialSeed();
    Renderer renderer;
    cdsdk::BackgroundChannel background;
    cdsdk::RedrawRequests redraw;
    cdsdk::Environment environment;
    beatmachine::AudioMotion audio;
    cdsdk::UpdateLoop updates, presentation;
    cdsdk::AudioWatch watch;
    cdsdk::AudioStatusWatch status;
    std::array<float, 63> bands{};
    uint32_t sampleRate = 48000;
    uint64_t lastAudio = 0, sentBeat = 0;
    bool sentStale = true;
    uint32_t audioStatus = CD_DATA_LOADING;
    FrameView latest;
    Frame retained;
    cdsdk::BackgroundSnapshot displayed;
    CdRect safe{};
    bool hidden = false;
    uint32_t traceRemaining = 0;
    uint32_t traceInterval = 1000;
    uint64_t traceAt = 0, audioPackets = 0;
    float rawPeak = 0, submittedPeak = 0;

    Impl(const CdCreateContext& context, cdsdk::Settings& values);
    void appearance();
    bool frozen() const;
    void subscribe();
    void schedule();
    void schedulePresentation();
    cdsdk::UpdateStep update(double seconds);
    void submitAudio(bool stale);
    void trace();
};

Instance::Impl::Impl(const CdCreateContext& context, cdsdk::Settings& values)
    : context(context),
      settings(values),
      kind(kindForId(context.plugin_id ? std::string_view(context.plugin_id) : std::string_view())),
      background(context) {
    columns = spectrumColumnsForId(context.plugin_id ? std::string_view(context.plugin_id) : std::string_view());
    renderer.bind(context);
    redraw.bind(context);
    environment.bind(context);
    updates.bind(context);
    presentation.bind(context);
    presentation.onUpdate([this](cybercanvas::AnimationTick) {
        return cdsdk::UpdateStep{latest.count != 0 && !frozen(), !frozen()};
    });
    updates.onUpdate([this](cybercanvas::AnimationTick tick) {
        return update(tick.delta);
    });
    std::array<char, 8> tracing{};
    size_t required = 0;
    const int traceResult = getenv_s(&required, tracing.data(), tracing.size(), "CD_FOUNTAIN_AUDIO_TRACE");
    traceRemaining = !traceResult && required == 2 && tracing[0] == '1' ? 12 : 0;
    if (!traceResult && required == 2 && tracing[0] == '2' && kind == Kind::Column) {
        traceRemaining = 360;
        traceInterval = 33;
    }
    appearance();
    const auto options = configuration(settings, choreographySeed, columns);
    background.create(makeWorker(kind, options), frameSnapshotBytes(options.count), 1000000000ull / kPhysicsHz,
                      CD_BACKGROUND_DISPLAY_PACED);
    subscribe();
    schedulePresentation();
}

void Instance::Impl::schedulePresentation() {
    if (frozen()) {
        renderer.releaseGpuParticles();
        presentation.stop();
    } else if (presentation.start(16, environment.snapshot().monotonic_ms) != CD_OK) {
        throw std::runtime_error("Cannot schedule fountain presentation");
    }
}

void Instance::Impl::schedule() {
    const bool spectrum = std::any_of(bands.begin(), bands.end(), [](float value) {
        return value >= .002f;
    });
    if (frozen() || !settings.at("music_reactive").integer || (!audio.active() && !spectrum)) {
        updates.stop();
    } else if (updates.start(33, environment.snapshot().monotonic_ms) != CD_OK) {
        throw std::runtime_error("Cannot schedule fountain audio updates");
    }
}

void Instance::Impl::subscribe() {
    watch.reset();
    status.reset();
    if (frozen() || !settings.at("music_reactive").integer) {
        return;
    }
    const cdsdk::Services services(context.host, context.host_context);
    const CdAudioOptions options{sizeof(CdAudioOptions), 63, 30, 0, nullptr};
    status = services.audioStatus(CD_SERVICE_FFT, options, [this](const CdAudioStatus& value) {
        audioStatus = value.status;
        schedule();
    });
    watch = services.audio(CD_SERVICE_FFT, options, [this](const cdsdk::AudioSnapshot& value) {
        if (frozen()) {
            return;
        }
        audioStatus = CD_DATA_READY;
        lastAudio = environment.snapshot().monotonic_ms;
        audio.feed(value.samples, value.sampleRate);
        sampleRate = value.sampleRate;
        ++audioPackets;
        bands.fill(0);
        for (size_t i = 0; i < std::min(value.samples.size(), bands.size()); ++i) {
            const auto sample = value.samples[i];
            rawPeak = std::max(rawPeak, std::isfinite(sample) ? sample : 0.f);
            bands[i] = std::isfinite(sample) && sample >= .002f ? std::clamp(sample, 0.f, 1.f) : 0;
        }
        // Deliver raw onsets immediately; the envelope timer may publish a stronger beat next tick.
        submitAudio(false);
        schedule();
    });
    if (watch.result() != CD_OK) {
        throw std::runtime_error("Music fountains require the Desktop audio.spectrum service");
    }
}

cdsdk::UpdateStep Instance::Impl::update(double seconds) {
    if (frozen() || !settings.at("music_reactive").integer) {
        return {};
    }
    const auto now = environment.snapshot().monotonic_ms;
    const bool stale = !lastAudio || now < lastAudio || now - lastAudio > 250 || audioStatus != CD_DATA_READY;
    const double gain = settings.at("gain").number;
    audio.advance(seconds, stale, gain);
    // FFT callbacks already deliver the current bands. Only new beats and source loss
    // need an additional command; resending every envelope tick doubles worker wakes.
    if (stale != sentStale || (!stale && audio.signal().beat != sentBeat)) {
        submitAudio(stale);
    }
    const bool spectrum = !stale && std::any_of(bands.begin(), bands.end(), [](float value) {
        return value >= .002f;
    });
    return {false, audio.active() || spectrum};
}

void Instance::Impl::submitAudio(bool stale) {
    const double gain = settings.at("gain").number;
    const auto& signal = audio.signal();
    Drive drive;
    drive.energy = float(std::max({signal.bass, signal.middle, signal.high}));
    drive.strength = float(signal.strength);
    drive.beat = signal.beat;
    drive.sampleRate = sampleRate;
    drive.rawValid = 1;
    drive.rawBands = stale ? std::array<float, 63>{} : bands;
    for (size_t i = 0; i < bands.size(); ++i) {
        drive.bands[i] = stale                    ? 0
                         : kind == Kind::Spectrum ? particleSpectrumResponse(bands[i], gain)
                                                  : spectrumResponse(bands[i], gain);
    }
    background.submit(2, std::as_bytes(std::span(&drive, 1)), sentBeat == drive.beat, 2);
    submittedPeak = *std::max_element(drive.bands.begin(), drive.bands.end());
    sentBeat = drive.beat;
    sentStale = stale;
}

void Instance::Impl::trace() {
    if (!traceRemaining || !context.host || !context.host->log) {
        return;
    }
    const auto now = environment.snapshot().monotonic_ms;
    if (now < traceAt || now - traceAt < traceInterval) {
        return;
    }
    traceAt = now;
    --traceRemaining;
    float minimum = 1, maximum = 0, height = 0;
    for (size_t i = 0; i < latest.count && i < latest.particles.size(); ++i) {
        const auto& particle = latest.particles[i];
        minimum = std::min(minimum, particle.spectrum);
        maximum = std::max(maximum, particle.spectrum);
        if (particle.opacity > 0) {
            height = std::max(height, 184 - particle.y);
        }
    }
    std::array<char, 2048> line{};
    const int length =
        std::snprintf(line.data(), line.size(),
                      "fountain-audio enabled=%lld status=%u packets=%llu rawPeak=%.6f submitted=%.4f "
                      "local=%.4f..%.4f visible=%u height=%.2f steps=%llu gain=%.2f time=%llu beats=%llu accented=%u "
                      "flash=%.4f onsets=%llu",
                      static_cast<long long>(settings.at("music_reactive").integer), audioStatus,
                      static_cast<unsigned long long>(audioPackets), rawPeak, submittedPeak, minimum, maximum,
                      latest.visible, height, static_cast<unsigned long long>(latest.steps), settings.at("gain").number,
                      static_cast<unsigned long long>(now), static_cast<unsigned long long>(latest.beats),
                      latest.accented, latest.accentMean, static_cast<unsigned long long>(latest.onsets));
    if (length > 0) {
        size_t used = std::min(size_t(length), line.size() - 1);
        if (kind == Kind::Column && line.size() - used > 8) {
            used += size_t(std::snprintf(line.data() + used, line.size() - used, " fft="));
            for (size_t i = 0; i < bands.size() && line.size() - used > 16; ++i) {
                const int written =
                    std::snprintf(line.data() + used, line.size() - used, "%s%.6f", i ? "," : "", bands[i]);
                if (written > 0) {
                    used += std::min(size_t(written), line.size() - used - 1);
                }
            }
        }
        context.host->log(context.host_context, 1, line.data(), uint32_t(used));
    }
    rawPeak = 0;
}

void Instance::Impl::appearance() {
    const auto style = fountainPalette(kind, cdsdk::widgetAppearance(settings));
    settings.define({{"accent", CD_SETTING_COLOR, style.accent},
                     {"foreground", CD_SETTING_COLOR, style.foreground},
                     {"secondary", CD_SETTING_COLOR, style.secondary}});
    renderer.configure(style, settings.at("tonal_particles").integer != 0, settings.at("colored_lights").integer != 0,
                       settings.at("lighting_mode").text == "whole");
}

bool Instance::Impl::frozen() const {
    return hidden || settings.at("reduced_motion").integer != 0;
}

Instance::Instance(const CdCreateContext& context)
    : settings(
          defaultSettings(kindForId(context.plugin_id ? std::string_view(context.plugin_id) : std::string_view()))),
      impl_(std::make_unique<Impl>(context, settings)) {}

Instance::~Instance() {
    impl_->watch.reset();
    impl_->status.reset();
    impl_->updates.stop();
    impl_->presentation.stop();
}

CdResult Instance::render(const CdFrame& frame) {
    auto& p = *impl_;
    {
        auto snapshot = p.background.acquire();
        if (snapshot) {
            FrameView view;
            if (!readFrameView(snapshot.bytes(), maximumParticles(p.kind), view)) {
                return CD_ERROR_BUFFER;
            }
            p.displayed = std::move(snapshot);
            p.latest = view;
            if (!p.retained.particles.empty()) {
                std::vector<Particle>().swap(p.retained.particles);
            }
        }
    }
    p.updates.beginFrame();
    p.presentation.beginFrame();
    p.redraw.beginFrame();
    p.trace();
    const auto now = uint64_t(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
    return p.renderer.render(p.kind, p.latest, frame, p.safe, now) ? CD_OK : CD_ERROR_INTERNAL;
}

void Instance::layoutChanged(const CdLayout& layout) {
    impl_->safe = layout.safe_content;
    invalidate();
}

void Instance::setPaused(bool paused) {
    auto& p = *impl_;
    p.hidden = paused;
    p.watch.reset();
    p.status.reset();
    p.updates.stop();
    p.presentation.stop();
    p.audio.clear();
    p.bands.fill(0);
    p.lastAudio = p.sentBeat = 0;
    p.sentStale = true;
    p.audioStatus = CD_DATA_LOADING;
    p.redraw.pause(paused);
    p.background.pause(p.frozen());
    if (p.frozen()) {
        p.renderer.releaseGpuParticles();
    }
    if (!paused) {
        p.subscribe();
        p.schedulePresentation();
        invalidate();
    }
}

CdResult Instance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    const auto result = next.apply(values, count);
    if (result != CD_OK) {
        return result;
    }
    const auto before = configuration(settings, impl_->choreographySeed, impl_->columns),
               after = configuration(next, impl_->choreographySeed, impl_->columns);
    const bool motion = next.at("reduced_motion").integer != settings.at("reduced_motion").integer;
    const bool music = before.musicReactive != after.musicReactive;
    if (before.count != after.count || impl_->background.replacing()) {
        if (impl_->displayed) {
            // Preserve the displayed pose once, then release the lease so the
            // retiring task can drain and admit the replacement asynchronously.
            if (!readFrameSnapshot(impl_->displayed.bytes(), maximumParticles(impl_->kind), impl_->retained)) {
                return CD_ERROR_BUFFER;
            }
            impl_->latest = {static_cast<const FrameHeader&>(impl_->retained), impl_->retained.particles};
            impl_->displayed.reset();
        }
        impl_->background.replace(makeWorker(impl_->kind, after), frameSnapshotBytes(after.count),
                                  1000000000ull / kPhysicsHz, CD_BACKGROUND_DISPLAY_PACED);
    } else if (before.radius != after.radius || before.speed != after.speed || music ||
               before.choreography != after.choreography || before.choreographySpeed != after.choreographySpeed ||
               before.beatSync != after.beatSync || before.randomChoreography != after.randomChoreography) {
        impl_->background.submit(1, std::as_bytes(std::span(&after, 1)), true, 1);
    }
    settings = std::move(next);
    impl_->appearance();
    if (motion || music) {
        setPaused(impl_->hidden);
    }
    invalidate();
    return CD_OK;
}

void Instance::invalidate() {
    impl_->redraw.invalidate();
}

std::array<uint64_t, 4> Instance::physicsCounters() const {
    const auto& frame = impl_->latest;
    return {frame.steps, frame.physicsNs, frame.count, frame.maximumPhysicsNs};
}
}  // namespace fountains
