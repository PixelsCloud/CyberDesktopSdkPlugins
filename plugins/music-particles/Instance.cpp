#include "plugins/music-particles/Instance.h"

#include <sdk/Appearance.h>
#include <sdk/Environment.h>
#include <sdk/Update.h>
#include <sdk/cpp/Background.h>
#include <sdk/cpp/Services.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "plugins/beat-machine/Model.h"
#include "plugins/music-particles/Model.h"
#include "plugins/music-particles/Renderer.h"
#include "plugins/widget-suite/Widget.h"

namespace musicparticles {
namespace {
cdsdk::WidgetAppearance normalizePalette(cdsdk::Settings& settings, Kind kind) {
    const auto appearance = particlePalette(kind, cdsdk::widgetAppearance(settings));
    settings.define({{"background", CD_SETTING_COLOR, appearance.surface},
                     {"background_gradient_end", CD_SETTING_COLOR, appearance.gradientEnd},
                     {"foreground", CD_SETTING_COLOR, appearance.foreground},
                     {"secondary", CD_SETTING_COLOR, appearance.secondary},
                     {"accent", CD_SETTING_COLOR, appearance.accent}});
    return appearance;
}
}  // namespace

struct Instance::Impl {
    CdCreateContext context;
    cdsdk::Settings& settings;
    Kind kind;
    Renderer renderer;
    cdsdk::Environment environment;
    cdsdk::BackgroundChannel background;
    cdsdk::UpdateLoop updates;
    cdsdk::AudioWatch watch;
    cdsdk::AudioStatusWatch status;
    cdsdk::RedrawRequests redraw;
    beatmachine::AudioMotion audio;
    widgetplugin::Spectrum spectrum;
    AudioBands frequencyBands;
    std::array<float, kParticleBands> sentFrequencies{};
    Frame latest{};
    CdRect safe{};
    uint64_t lastAudio = 0, sentBeat = 0;
    uint32_t audioStatus = CD_DATA_LOADING;
    uint32_t sampleRate = 48000;
    bool hidden = false;
    Impl(const CdCreateContext& source, cdsdk::Settings& values);
    bool frozen() const;
    void subscribe();
    void schedule();
    cdsdk::UpdateStep update(double seconds);
};

Instance::Impl::Impl(const CdCreateContext& source, cdsdk::Settings& values)
    : context(source),
      settings(values),
      kind(source.plugin_id && std::string_view(source.plugin_id).find("particle-vortex") != std::string_view::npos
               ? Kind::Vortex
               : Kind::Bounce),
      background(source, makeWorker(kind), sizeof(Frame), 33333333) {
    renderer.bind(source);
    auto appearance = normalizePalette(settings, kind);
    appearance.shadow = settings.at("show_shadow").integer != 0;
    renderer.configure(appearance, settings.at("ball_shading").integer != 0);
    environment.bind(source);
    redraw.bind(source);
    updates.bind(source);
    updates.onUpdate([this](cybercanvas::AnimationTick tick) {
        return update(tick.delta);
    });
    updates.onInvalidate([this] {
        redraw.invalidate();
    });
    subscribe();
}

bool Instance::Impl::frozen() const {
    return hidden || settings.at("reduced_motion").integer != 0;
}

void Instance::Impl::schedule() {
    background.pause(frozen());
    const auto present = [](float value) {
        return value > .0005f;
    };
    const bool spectrumActive = std::any_of(spectrum.input.begin(), spectrum.input.end(), present) ||
                                std::any_of(spectrum.level.begin(), spectrum.level.end(), present);
    if (frozen() || (!audio.active() && !spectrumActive)) {
        updates.stop();
    } else if (updates.start(33, environment.snapshot().monotonic_ms) != CD_OK) {
        throw std::runtime_error("Cannot schedule particle audio updates");
    }
}

void Instance::Impl::subscribe() {
    watch.reset();
    status.reset();
    if (frozen()) {
        return;
    }
    const cdsdk::Services services(context.host, context.host_context);
    const CdAudioOptions options{sizeof(CdAudioOptions), 63, 30, 0, nullptr};
    status = services.audioStatus(CD_SERVICE_FFT, options, [this](const CdAudioStatus& value) {
        audioStatus = value.status;
        if (audioStatus != CD_DATA_READY && audio.active()) {
            schedule();
        }
    });
    watch = services.audio(CD_SERVICE_FFT, options, [this](const cdsdk::AudioSnapshot& value) {
        if (frozen()) {
            return;
        }
        audioStatus = CD_DATA_READY;
        sampleRate = value.sampleRate;
        audio.feed(value.samples, value.sampleRate);
        spectrum.feed(value.samples.data(), uint32_t(value.samples.size()));
        lastAudio = environment.snapshot().monotonic_ms;
        schedule();
    });
    if (watch.result() != CD_OK) {
        throw std::runtime_error("Particle music requires the Desktop audio.spectrum service");
    }
}

cdsdk::UpdateStep Instance::Impl::update(double seconds) {
    if (frozen()) {
        return {};
    }
    const auto now = environment.snapshot().monotonic_ms;
    const bool stale = !lastAudio || now < lastAudio || now - lastAudio > 250 || audioStatus != CD_DATA_READY;
    audio.advance(seconds, stale, settings.at("gain").number);
    spectrum.advance(float(seconds), stale, settings.at("gain").number, 170);
    const auto& signal = audio.signal();
    Drive drive;
    drive.energy = float(std::max({signal.bass, signal.middle, signal.high}));
    drive.strength = float(signal.strength);
    drive.beat = signal.beat;
    if (kind == Kind::Vortex) {
        drive.frequencies = frequencyBands.sample(spectrum.level, sampleRate);
    }
    for (size_t i = 0; i < drive.bands.size(); ++i) {
        drive.bands[i] = spectrum.range(i * 63. / 6, (i + 1) * 63. / 6 - 1);
    }
    bool event = sentBeat != drive.beat;
    for (size_t i = 0; i < kParticleBands; ++i) {
        event |= frequencyAttack(sentFrequencies[i], drive.frequencies[i]) > 0;
    }
    background.submit(1, std::as_bytes(std::span(&drive, 1)), !event, 1);
    sentBeat = drive.beat;
    sentFrequencies = drive.frequencies;
    const auto present = [](float value) {
        return value > .0005f;
    };
    const bool alive = audio.active() || std::any_of(spectrum.level.begin(), spectrum.level.end(), present) ||
                       (!stale && std::any_of(spectrum.input.begin(), spectrum.input.end(), present));
    // The host publishes and locally invalidates physics snapshots independently.
    return {false, alive};
}

Instance::Instance(const CdCreateContext& context)
    : settings(cdsdk::modernSettings({{"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
                                      {"reduced_motion", CD_SETTING_TOGGLE, 0},
                                      {"ball_shading", CD_SETTING_TOGGLE, 1},
                                      {"show_shadow", CD_SETTING_TOGGLE, 1}})),
      impl_(std::make_unique<Impl>(context, settings)) {}

Instance::~Instance() {
    impl_->watch.reset();
    impl_->status.reset();
    impl_->updates.stop();
}

CdResult Instance::render(const CdFrame& frame) {
    auto& p = *impl_;
    p.background.consume(&p.latest, sizeof(p.latest));
    p.updates.beginFrame();
    p.redraw.beginFrame();
    return p.renderer.render(p.kind, p.latest, frame, p.safe) ? CD_OK : CD_ERROR_INTERNAL;
}

void Instance::layoutChanged(const CdLayout& layout) {
    const auto safe = layout.safe_content;
    if (std::isfinite(safe.x) && std::isfinite(safe.y) && std::isfinite(safe.width) && std::isfinite(safe.height) &&
        safe.width > 0 && safe.height > 0) {
        impl_->safe = safe;
    } else {
        impl_->safe = {};
    }
    invalidate();
}

void Instance::setPaused(bool paused) {
    auto& p = *impl_;
    p.hidden = paused;
    p.watch.reset();
    p.status.reset();
    p.updates.stop();
    p.audio.clear();
    p.spectrum = {};
    p.lastAudio = p.sentBeat = 0;
    p.sentFrequencies.fill(0);
    p.redraw.pause(paused);
    p.background.pause(p.frozen());
    if (!paused) {
        p.subscribe();
        invalidate();
    }
}

CdResult Instance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    const auto result = next.apply(values, count);
    if (result != CD_OK) {
        return result;
    }
    const bool motion = next.at("reduced_motion").integer != settings.at("reduced_motion").integer;
    settings = std::move(next);
    auto appearance = normalizePalette(settings, impl_->kind);
    appearance.shadow = settings.at("show_shadow").integer != 0;
    impl_->renderer.configure(appearance, settings.at("ball_shading").integer != 0);
    if (motion) {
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
    return {frame.steps, frame.physicsNs, frame.awake, frame.maximumPhysicsNs};
}
}  // namespace musicparticles
