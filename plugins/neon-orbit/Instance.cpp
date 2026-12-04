#include "plugins/neon-orbit/Instance.h"

#include <sdk/Environment.h>
#include <sdk/Update.h>
#include <sdk/cpp/Services.h>
#include <sdk/services/DataServices.h>

#include <utility>

#include "plugins/neon-orbit/Model.h"
#include "plugins/neon-orbit/Renderer.h"

namespace neonorbit {
struct Instance::Impl {
    CdCreateContext create;
    cdsdk::Settings& settings;
    Model model;
    Renderer renderer;
    cdsdk::Environment environment;
    cdsdk::UpdateLoop updates;
    cdsdk::RedrawRequests redraw;
    cdsdk::AudioWatch watch;
    cdsdk::AudioStatusWatch status;
    CdRect safe{};
    uint64_t lastAudio = 0;
    uint32_t audioStatus = CD_DATA_LOADING;
    bool hidden = false, lightPanel = false;

    Impl(const CdCreateContext& context, cdsdk::Settings& values);
    bool frozen() const;
    void schedule();
};

Instance::Impl::Impl(const CdCreateContext& context, cdsdk::Settings& values) : create(context), settings(values) {
    renderer.bind(context);
    environment.bind(context);
    redraw.bind(context);
    updates.bind(context);
    updates.onUpdate([this](cybercanvas::AnimationTick tick) {
        if (frozen()) {
            return cdsdk::UpdateStep{};
        }
        const auto now = environment.snapshot().monotonic_ms;
        const bool stale = !settings.at("music_reactive").integer || !lastAudio || now < lastAudio ||
                           now - lastAudio > 300 || audioStatus != CD_DATA_READY;
        model.advance(tick.delta, stale, settings.at("gain").number, settings.at("speed").number,
                      unsigned(settings.at("triangles").integer));
        return cdsdk::UpdateStep{true, true};
    });
}

bool Instance::Impl::frozen() const {
    return hidden || !settings.at("playing").integer || settings.at("reduced_motion").integer;
}

void Instance::Impl::schedule() {
    updates.stop();
    watch.reset();
    status.reset();
    model.clearInput();
    lastAudio = 0;
    audioStatus = CD_DATA_LOADING;
    if (frozen()) {
        renderer.release();
        return;
    }
    if (settings.at("music_reactive").integer) {
        const cdsdk::Services services(create.host, create.host_context);
        const CdAudioOptions options{sizeof(options), 63, 30, 0, nullptr};
        status = services.audioStatus(CD_SERVICE_FFT, options, [this](const CdAudioStatus& value) {
            audioStatus = value.status;
        });
        watch = services.audio(CD_SERVICE_FFT, options, [this](const cdsdk::AudioSnapshot& value) {
            if (!frozen()) {
                model.feed(value.samples, value.sampleRate);
                lastAudio = environment.snapshot().monotonic_ms;
                audioStatus = CD_DATA_READY;
            }
        });
    }
    updates.start(settings.at("fps").text == "30" ? 33 : 16, environment.snapshot().monotonic_ms);
}

Instance::Instance(const CdCreateContext& context)
    : settings{{"playing", CD_SETTING_TOGGLE, 1},
               {"music_reactive", CD_SETTING_TOGGLE, 1},
               {"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
               {"speed", CD_SETTING_NUMBER, 0, 1, {}, .25, 2},
               {"glow", CD_SETTING_NUMBER, 0, 1, {}, 0, 2},
               {"triangles", CD_SETTING_INTEGER, 36, 0, {}, 8, 64},
               {"stars", CD_SETTING_TOGGLE, 1},
               {"water", CD_SETTING_TOGGLE, 1},
               {"background", CD_SETTING_TOGGLE, 1},
               {"color", CD_SETTING_COLOR, 0xEDADFFFF},
               {"fps", CD_SETTING_CHOICE, 0, 0, "60", 0, 0, {"30", "60"}},
               {"reduced_motion", CD_SETTING_TOGGLE, 0}},
      impl_(std::make_unique<Impl>(context, settings)) {
    impl_->schedule();
}

Instance::~Instance() {
    impl_->updates.stop();
    impl_->watch.reset();
    impl_->status.reset();
}

CdResult Instance::render(const CdFrame& frame) {
    auto& p = *impl_;
    p.updates.beginFrame();
    p.redraw.beginFrame();
    const Appearance appearance{uint32_t(settings.at("color").integer),
                                unsigned(settings.at("triangles").integer),
                                settings.at("glow").number,
                                settings.at("stars").integer != 0,
                                settings.at("water").integer != 0,
                                settings.at("background").integer != 0,
                                p.lightPanel};
    return p.renderer.render(p.model.state(), appearance, frame, p.safe) ? CD_OK : CD_ERROR_INTERNAL;
}

void Instance::layoutChanged(const CdLayout& layout) {
    impl_->safe = layout.safe_content;
    impl_->lightPanel = impl_->environment.snapshot().theme == CD_ENV_THEME_LIGHT;
    invalidate();
}

void Instance::setPaused(bool paused) {
    impl_->hidden = paused;
    impl_->redraw.pause(paused);
    impl_->schedule();
    if (!paused) {
        invalidate();
    }
}

CdResult Instance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    const auto result = next.apply(values, count);
    if (result != CD_OK) {
        return result;
    }
    const bool schedule = next.at("playing").integer != settings.at("playing").integer ||
                          next.at("music_reactive").integer != settings.at("music_reactive").integer ||
                          next.at("reduced_motion").integer != settings.at("reduced_motion").integer ||
                          next.at("fps").text != settings.at("fps").text;
    settings = std::move(next);
    if (schedule) {
        impl_->schedule();
    }
    invalidate();
    return CD_OK;
}

void Instance::invalidate() {
    impl_->redraw.invalidate();
}
}  // namespace neonorbit
