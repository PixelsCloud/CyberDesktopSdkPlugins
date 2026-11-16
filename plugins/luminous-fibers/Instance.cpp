#include "plugins/luminous-fibers/Instance.h"

#include <sdk/Appearance.h>
#include <sdk/Environment.h>
#include <sdk/Update.h>
#include <sdk/cpp/Services.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "plugins/luminous-fibers/Model.h"
#include "plugins/luminous-fibers/Renderer.h"

namespace luminousfibers {
namespace {
void colors(cdsdk::Settings& settings, const CdSettingValue* supplied = nullptr, uint32_t count = 0) {
    const auto style = palette(settings.at("theme").text);
    const auto value = [&](const char* key, uint32_t fallback) -> int64_t {
        for (uint32_t i = 0; i < count; ++i) {
            if (supplied[i].id && !std::strcmp(supplied[i].id, key)) {
                return settings.at(key).integer;
            }
        }
        return fallback;
    };
    settings.define({{"background", CD_SETTING_COLOR, value("background", style.surface)},
                     {"background_gradient_end", CD_SETTING_COLOR, value("background_gradient_end", style.gradientEnd)},
                     {"accent", CD_SETTING_COLOR, value("accent", style.accent)},
                     {"secondary", CD_SETTING_COLOR, value("secondary", style.secondary)},
                     {"foreground", CD_SETTING_COLOR, value("foreground", style.foreground)}});
}

cdsdk::Settings defaults() {
    auto result = cdsdk::modernSettings({{"theme", CD_SETTING_CHOICE, 0, 0, "dark", 0, 0, {"light", "dark", "color"}},
                                         {"gain", CD_SETTING_NUMBER, 0, 1.6, {}, .25, 5},
                                         {"release_ms", CD_SETTING_NUMBER, 0, 190, {}, 60, 600},
                                         {"glow", CD_SETTING_NUMBER, 0, 1, {}, .25, 1.5},
                                         {"colored_tips", CD_SETTING_TOGGLE, 1},
                                         {"reduced_motion", CD_SETTING_TOGGLE, 0}});
    result.define({{"background_fill", CD_SETTING_CHOICE, 0, 0, "linear", 0, 0, {"solid", "linear"}}});
    colors(result);
    return result;
}
}  // namespace

struct Instance::Impl {
    CdCreateContext context;
    cdsdk::Settings& settings;
    Model model;
    Renderer renderer;
    cdsdk::Environment environment;
    cdsdk::UpdateLoop updates;
    cdsdk::AudioWatch audio;
    cdsdk::AudioStatusWatch status;
    cdsdk::RedrawRequests redraw;
    CdRect safe{};
    uint64_t lastAudio = 0;
    bool hidden = false, received = false;
    uint32_t audioStatus = CD_DATA_LOADING;
    Impl(const CdCreateContext& source, cdsdk::Settings& values);
    bool frozen() const;
    void configure();
    void subscribe();
    void schedule();
    cdsdk::UpdateStep update(double seconds);
};

Instance::Impl::Impl(const CdCreateContext& source, cdsdk::Settings& values) : context(source), settings(values) {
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

void Instance::Impl::configure() {
    auto appearance = cdsdk::widgetAppearance(settings);
    appearance.shadow = false;
    renderer.configure(appearance, settings.at("glow").number, settings.at("colored_tips").integer != 0);
}

void Instance::Impl::subscribe() {
    audio.reset();
    status.reset();
    if (frozen()) {
        return;
    }
    const cdsdk::Services services(context.host, context.host_context);
    const CdAudioOptions options{sizeof(CdAudioOptions), uint32_t(kBands), 30, 0, nullptr};
    status = services.audioStatus(CD_SERVICE_FFT, options, [this](const CdAudioStatus& value) {
        audioStatus = value.status;
        if (audioStatus != CD_DATA_READY) {
            model.resetInput();
        }
        schedule();
    });
    audio = services.audio(CD_SERVICE_FFT, options, [this](const cdsdk::AudioSnapshot& value) {
        if (frozen()) {
            return;
        }
        // FFT-only snapshots legitimately have sampleRate=0. The host already
        // publishes stable logarithmic 20Hz..16kHz bands; no PCM capture here.
        model.feed(value.samples);
        received = true;
        audioStatus = CD_DATA_READY;
        lastAudio = environment.snapshot().monotonic_ms;
        schedule();
    });
    if (audio.result() != CD_OK) {
        throw std::runtime_error("Luminous fibers requires audio.spectrum");
    }
}

void Instance::Impl::schedule() {
    if (frozen() || !model.active()) {
        updates.stop();
    } else if (updates.start(33, environment.snapshot().monotonic_ms) != CD_OK) {
        throw std::runtime_error("Cannot schedule luminous fibers");
    }
}

cdsdk::UpdateStep Instance::Impl::update(double seconds) {
    if (frozen()) {
        return {};
    }
    const auto now = environment.snapshot().monotonic_ms;
    const bool stale = !received || now < lastAudio || now - lastAudio > 250 || audioStatus != CD_DATA_READY;
    const bool changed = model.advance(seconds, stale, settings.at("gain").number, settings.at("release_ms").number);
    return {changed, model.active()};
}

Instance::Instance(const CdCreateContext& context)
    : settings(defaults()), impl_(std::make_unique<Impl>(context, settings)) {}

Instance::~Instance() {
    impl_->audio.reset();
    impl_->status.reset();
    impl_->updates.stop();
}

CdResult Instance::render(const CdFrame& frame) {
    auto& p = *impl_;
    p.updates.beginFrame();
    p.redraw.beginFrame();
    return p.renderer.render(p.model.frame(), frame, p.safe) ? CD_OK : CD_ERROR_INTERNAL;
}

void Instance::layoutChanged(const CdLayout& layout) {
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
    p.model.resetInput();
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
    if (next.at("theme").text != settings.at("theme").text) {
        colors(next, values, count);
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
}  // namespace luminousfibers
