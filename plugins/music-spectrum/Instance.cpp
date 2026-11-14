#include "plugins/music-spectrum/Instance.h"

#include <sdk/Appearance.h>
#include <sdk/Environment.h>
#include <sdk/Update.h>
#include <sdk/cpp/Services.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

#include "plugins/music-spectrum/Renderer.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"
#include "plugins/widget-suite/Widget.h"

namespace musicspectrum {
struct Instance::Impl {
    CdCreateContext context;
    cdsdk::Settings& settings;
    Kind kind;
    std::unique_ptr<Rhythm> rhythm;
    Renderer renderer;
    cdsdk::Environment environment;
    cdsdk::UpdateLoop updates;
    cdsdk::AudioWatch audio;
    cdsdk::AudioStatusWatch status;
    cdsdk::RedrawRequests redraw;
    widgetplugin::Spectrum spectrum;
    CdRect safe{};
    uint64_t lastAudio = 0;
    uint32_t audioStatus = CD_DATA_LOADING;
    uint32_t layoutRows = 0;
    bool hidden = false, received = false;
    Impl(const CdCreateContext& source, cdsdk::Settings& values);
    bool frozen() const;
    bool active(bool stale) const;
    void configure();
    void subscribe();
    void schedule();
    cdsdk::UpdateStep update(double seconds);
};

Instance::Impl::Impl(const CdCreateContext& source, cdsdk::Settings& values)
    : context(source),
      settings(values),
      kind(kindForId(source.plugin_id)),
      rhythm(isRhythm(kind) ? std::make_unique<Rhythm>(kind) : nullptr) {
    renderer.bind(source);
    configure();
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

bool Instance::Impl::active(bool stale) const {
    if (rhythm) {
        return rhythm->active();
    }
    const auto present = [](float value) {
        return value > .0005f;
    };
    return (!stale && std::any_of(spectrum.input.begin(), spectrum.input.end(), present)) ||
           std::any_of(spectrum.level.begin(), spectrum.level.end(), present) ||
           std::any_of(spectrum.peak.begin(), spectrum.peak.end(), present);
}

void Instance::Impl::configure() {
    auto appearance = spectrumPalette(kind, cdsdk::widgetAppearance(settings));
    settings.define({{"background", CD_SETTING_COLOR, appearance.surface},
                     {"background_gradient_end", CD_SETTING_COLOR, appearance.gradientEnd},
                     {"foreground", CD_SETTING_COLOR, appearance.foreground},
                     {"secondary", CD_SETTING_COLOR, appearance.secondary},
                     {"accent", CD_SETTING_COLOR, appearance.accent}});
    appearance.shadow = settings.at("show_shadow").integer != 0;
    renderer.configure(appearance);
}

void Instance::Impl::subscribe() {
    audio.reset();
    status.reset();
    if (frozen()) {
        return;
    }
    const cdsdk::Services services(context.host, context.host_context);
    const CdAudioOptions options{sizeof(CdAudioOptions), 63, 30, 0, nullptr};
    status = services.audioStatus(CD_SERVICE_FFT, options, [this](const CdAudioStatus& value) {
        audioStatus = value.status;
        if (audioStatus != CD_DATA_READY) {
            spectrum.input.fill(0);
            if (rhythm) {
                rhythm->resetInput();
            }
        }
        schedule();
    });
    audio = services.audio(CD_SERVICE_FFT, options, [this](const cdsdk::AudioSnapshot& value) {
        if (frozen()) {
            return;
        }
        // FFT snapshots do not require a PCM sample rate. The service already
        // delivers logarithmically spaced 20Hz..16kHz bands in fixed order.
        if (rhythm) {
            rhythm->feed(value.samples, value.sampleRate);
        } else {
            spectrum.feed(value.samples.data(), uint32_t(value.samples.size()));
        }
        audioStatus = CD_DATA_READY;
        received = true;
        lastAudio = environment.snapshot().monotonic_ms;
        schedule();
    });
    if (audio.result() != CD_OK) {
        throw std::runtime_error("Music spectrum requires the Desktop audio.spectrum service");
    }
}

void Instance::Impl::schedule() {
    if (frozen() || !active(audioStatus != CD_DATA_READY)) {
        updates.stop();
    } else if (updates.start(33, environment.snapshot().monotonic_ms) != CD_OK) {
        throw std::runtime_error("Cannot schedule music spectrum updates");
    }
}

cdsdk::UpdateStep Instance::Impl::update(double seconds) {
    if (frozen()) {
        return {};
    }
    const auto now = environment.snapshot().monotonic_ms;
    const bool stale = !received || now < lastAudio || now - lastAudio > 250 || audioStatus != CD_DATA_READY;
    if (rhythm) {
        const bool changed =
            rhythm->advance(seconds, stale, settings.at("gain").number, settings.at("release_ms").number);
        return {changed, rhythm->active()};
    }
    const bool changed =
        spectrum.advance(float(seconds), stale, settings.at("gain").number, settings.at("release_ms").number);
    return {changed, active(stale)};
}

Instance::Instance(const CdCreateContext& context)
    : settings(cdsdk::modernSettings({{"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
                                      {"release_ms", CD_SETTING_NUMBER, 0, 170, {}, 60, 500},
                                      {"reduced_motion", CD_SETTING_TOGGLE, 0},
                                      {"show_shadow", CD_SETTING_TOGGLE, 1}})),
      impl_(std::make_unique<Impl>(context, settings)) {}

Instance::~Instance() {
    impl_->audio.reset();
    impl_->status.reset();
    impl_->updates.stop();
}

CdResult Instance::render(const CdFrame& frame) {
    auto& p = *impl_;
    p.updates.beginFrame();
    p.redraw.beginFrame();
    return p.renderer.render(p.kind, spectrumView(p.kind, p.spectrum), frame, p.safe,
                             p.rhythm ? &p.rhythm->frame() : nullptr, p.layoutRows)
               ? CD_OK
               : CD_ERROR_INTERNAL;
}

void Instance::layoutChanged(const CdLayout& layout) {
    if (impl_->kind == Kind::Flaps || impl_->kind == Kind::Trail || impl_->kind == Kind::Zigzag ||
        impl_->kind == Kind::Bilateral) {
        impl_->layoutRows = layout.cell_count == 4 ? 1 : (layout.cell_count == 8 ? 2 : 0);
    }
    const auto safe = layout.safe_content;
    impl_->safe = std::isfinite(safe.x) && std::isfinite(safe.y) && std::isfinite(safe.width) &&
                          std::isfinite(safe.height) && safe.width > 0 && safe.height > 0
                      ? safe
                      : CdRect{};
    invalidate();
}

void Instance::setPaused(bool paused) {
    auto& p = *impl_;
    p.hidden = paused;
    p.audio.reset();
    p.status.reset();
    p.updates.stop();
    p.spectrum.input.fill(0);
    if (p.rhythm) {
        p.rhythm->resetInput();
    }
    p.lastAudio = 0;
    p.received = false;
    p.redraw.pause(paused);
    if (!p.frozen()) {
        p.subscribe();
        p.schedule();
    }
    invalidate();
}

CdResult Instance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    const auto result = next.apply(values, count);
    if (result != CD_OK) {
        return result;
    }
    const bool motion = next.at("reduced_motion").integer != settings.at("reduced_motion").integer;
    settings = std::move(next);
    impl_->configure();
    if (motion) {
        setPaused(impl_->hidden);
    }
    invalidate();
    return CD_OK;
}

void Instance::invalidate() {
    impl_->redraw.invalidate();
}
}  // namespace musicspectrum
