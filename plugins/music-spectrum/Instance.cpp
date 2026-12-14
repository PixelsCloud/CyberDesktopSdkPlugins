#include "plugins/music-spectrum/Instance.h"

#include <sdk/Appearance.h>
#include <sdk/Environment.h>
#include <sdk/Update.h>
#include <sdk/WindowsFonts.h>
#include <sdk/cpp/Services.h>
#include <sdk/cpp/Snapshots.h>
#include <sdk/services/DataServices.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "plugins/music-spectrum/Prism.h"
#include "plugins/music-spectrum/Renderer.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"
#include "plugins/widget-suite/Widget.h"

namespace musicspectrum {
namespace {
struct Track {
    using Watch = cdsdk::Watch<CdMediaInfo, CdMediaInfo>;
    Watch watch;
    std::string title, artist;
    widgetplugin::Media timeline;
    PrismCaption caption;
    int displayedSecond = -1;

    bool receive(const CdMediaInfo& value, uint64_t now);
    void updateClock(uint64_t now);
};

bool Track::receive(const CdMediaInfo& value, uint64_t now) {
    const bool available = value.source_id && *value.source_id;
    const std::string_view newTitle = available && value.title ? value.title : "";
    const std::string_view newArtist = available && value.artist ? value.artist : "";
    const bool changed = title != newTitle || artist != newArtist;
    if (changed) {
        title = newTitle;
        artist = newArtist;
        caption.title = cdsdk::fontWide(title);
        caption.artist = cdsdk::fontWide(artist);
    }
    timeline.duration = available && std::isfinite(value.duration_seconds) ? std::max(0., value.duration_seconds) : 0;
    timeline.position = std::isfinite(value.position_seconds) ? std::max(0., value.position_seconds) : 0;
    timeline.sampledAt = value.sampled_at_ms;
    timeline.status = value.status;
    timeline.rate = std::isfinite(value.playback_rate) ? std::clamp(value.playback_rate, 0., 16.) : 1;
    const int before = displayedSecond;
    updateClock(now);
    return changed || before != displayedSecond;
}

void Track::updateClock(uint64_t now) {
    const int second =
        timeline.duration > 0 ? int(std::min(2147483647., widgetplugin::mediaPosition(timeline, now))) : -1;
    if (second != displayedSecond) {
        caption.elapsed = second < 0 ? L""
                                     : std::to_wstring(second / 60) + (second % 60 < 10 ? L":0" : L":") +
                                           std::to_wstring(second % 60);
        displayedSecond = second;
    }
}
}  // namespace

struct Instance::Impl {
    CdCreateContext context;
    cdsdk::Settings& settings;
    Kind kind;
    std::unique_ptr<Rhythm> rhythm;
    Renderer renderer;
    std::unique_ptr<Track> track;
    cdsdk::Environment environment;
    cdsdk::UpdateLoop updates;
    cdsdk::AudioWatch audio;
    cdsdk::AudioStatusWatch status;
    cdsdk::RedrawRequests redraw;
    widgetplugin::Spectrum spectrum;
    CdRect safe{};
    uint64_t lastAudio = 0;
    double motionSeconds = 0;
    double sparkTail = 0;
    bool waveTail = false;
    uint32_t audioStatus = CD_DATA_LOADING;
    uint32_t layoutRows = 0, layoutCells = 0;
    bool hidden = false, received = false;
    Impl(const CdCreateContext& source, cdsdk::Settings& values);
    bool frozen() const;
    bool active(bool stale) const;
    void configure(cdsdk::WidgetAppearance appearance);
    void subscribe();
    void schedule();
    cdsdk::UpdateStep update(double seconds);
};

Instance::Impl::Impl(const CdCreateContext& source, cdsdk::Settings& values)
    : context(source),
      settings(values),
      kind(kindForId(source.plugin_id)),
      rhythm(isRhythm(kind) ? std::make_unique<Rhythm>(kind) : nullptr) {
    if (kind == Kind::Prism || kind == Kind::NeonEars) {
        track = std::make_unique<Track>();
    }
    if (kind == Kind::Prism) {
        settings.define({{"beat_scale", CD_SETTING_TOGGLE, 1}});
    }
    if (kind == Kind::Mirror || kind == Kind::StageLights) {
        settings.define({{"cycle_colors", CD_SETTING_TOGGLE, 0}});
    }
    if (kind == Kind::Topography || kind == Kind::AzureRing) {
        settings.define({{"flow_gradient", CD_SETTING_TOGGLE, 1},
                         {"random_palette", CD_SETTING_TOGGLE, 1},
                         {"gradient_color", CD_SETTING_COLOR, 0xFF74B6FF}});
    }
    renderer.bind(source);
    const auto appearance = spectrumPalette(kind, cdsdk::widgetAppearance(settings));
    settings.define({{"background", CD_SETTING_COLOR, appearance.surface},
                     {"background_gradient_end", CD_SETTING_COLOR, appearance.gradientEnd},
                     {"foreground", CD_SETTING_COLOR, appearance.foreground},
                     {"secondary", CD_SETTING_COLOR, appearance.secondary},
                     {"accent", CD_SETTING_COLOR, appearance.accent}});
    configure(appearance);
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
    if (kind == Kind::RoseCubes) {
        schedule();
    }
}

bool Instance::Impl::frozen() const {
    return hidden || settings.at("reduced_motion").integer != 0;
}

bool Instance::Impl::active(bool stale) const {
    if (rhythm) {
        return rhythm->active() || sparkTail > 0;
    }
    const auto present = [](float value) {
        return value > .0005f;
    };
    return kind == Kind::RoseCubes || waveTail || sparkTail > 0 ||
           (!stale && std::any_of(spectrum.input.begin(), spectrum.input.end(), present)) ||
           std::any_of(spectrum.level.begin(), spectrum.level.end(), present) ||
           std::any_of(spectrum.peak.begin(), spectrum.peak.end(), present);
}

void Instance::Impl::configure(cdsdk::WidgetAppearance appearance) {
    appearance.shadow = kind != Kind::OrbitScore && settings.at("show_shadow").integer != 0;
    std::optional<uint32_t> gradientEnd;
    if ((kind == Kind::Topography || kind == Kind::AzureRing) && settings.at("flow_gradient").integer) {
        gradientEnd = static_cast<uint32_t>(settings.at("gradient_color").integer);
    }
    const bool cycle = kind == Kind::Mirror ? settings.at("cycle_colors").integer != 0
                                            : gradientEnd && settings.at("random_palette").integer;
    renderer.configure(appearance, gradientEnd, cycle);
}

void Instance::Impl::subscribe() {
    audio.reset();
    status.reset();
    if (frozen()) {
        return;
    }
    const cdsdk::Services services(context.host, context.host_context);
    if (track) {
        CdMediaServiceApi api{};
        if (services.query(CD_SERVICE_MEDIA, api) == CD_OK && api.subscribe) {
            // Borrow the callback payload so a title update never copies album cover pixels.
            track->watch = Track::Watch(
                context.host, context.host_context,
                [this](const CdMediaInfo& value) {
                    if (kind == Kind::NeonEars ? renderer.receiveCover(value)
                                               : track->receive(value, environment.snapshot().monotonic_ms)) {
                        redraw.invalidate();
                    }
                },
                [&](CdMediaCallback callback, void* user, uint64_t* token) {
                    return api.subscribe(context.host_context, "auto", callback, user, token);
                });
        }
    }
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
    if (audio.result() != CD_OK && kind != Kind::RoseCubes) {
        throw std::runtime_error("Music spectrum requires the Desktop audio.spectrum service");
    }
}

void Instance::Impl::schedule() {
    if (frozen() || !active(audioStatus != CD_DATA_READY)) {
        updates.stop();
    } else if (updates.start(kind == Kind::Prism ? 22 : 33, environment.snapshot().monotonic_ms) != CD_OK) {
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
        if (kind == Kind::NeonEars) {
            const bool sounding = rhythm->active();
            const bool hadTail = sparkTail > 0;
            sparkTail = sounding ? 1.65 : std::max(0., sparkTail - seconds);
            motionSeconds += std::clamp(seconds, 0., .25);
            return {changed || sounding || hadTail, sounding || sparkTail > 0};
        }
        const bool running = rhythm->active();
        if (kind == Kind::LightTunnel && running) {
            motionSeconds += std::clamp(seconds, 0., .25) * (1. + 1.8 * rhythm->frame().pulse[0]);
            return {true, true};
        }
        if ((kind == Kind::Topography || kind == Kind::Prism || kind == Kind::StageLights ||
             kind == Kind::CarnivalOrb || kind == Kind::EchoPortal) &&
            running) {
            motionSeconds += std::clamp(seconds, 0., .25);
            return {true, true};
        }
        return {changed, running};
    }
    if (kind == Kind::OrbitScore) {
        const bool previousTail = waveTail;
        const auto bands = stale ? std::span<const float>{} : std::span<const float>{spectrum.input};
        waveTail = renderer.advanceOrbitScore(bands, seconds, settings.at("gain").number);
        return {waveTail || previousTail, active(stale)};
    }
    const bool changed =
        spectrum.advance(float(seconds), stale, settings.at("gain").number, settings.at("release_ms").number);
    if (kind == Kind::RoseCubes) {
        motionSeconds = std::fmod(motionSeconds + std::clamp(seconds, 0., .25), 60.);
        return {true, true};
    }
    if (kind == Kind::DotWave) {
        const bool previousTail = waveTail;
        waveTail = renderer.advanceDotWave(spectrumView(kind, spectrum), seconds);
        return {changed || waveTail || previousTail, active(stale)};
    }
    const bool wasAnimatingSparks = sparkTail > 0;
    if (kind == Kind::Mirror || kind == Kind::PhotonString) {
        const bool emitting = std::any_of(spectrum.level.begin(), spectrum.level.end(), [](float level) {
            return level > .03f;
        });
        sparkTail = emitting ? (kind == Kind::PhotonString ? 1.65 : 1.35) : std::max(0., sparkTail - seconds);
    }
    const bool running = active(stale);
    if ((kind == Kind::AzureRing || kind == Kind::Mirror || kind == Kind::PhotonString) &&
        (running || wasAnimatingSparks)) {
        motionSeconds += std::clamp(seconds, 0., .25);
        return {true, running};
    }
    return {changed, running};
}

Instance::Instance(const CdCreateContext& context)
    : settings(cdsdk::modernSettings({{"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
                                      {"release_ms", CD_SETTING_NUMBER, 0, 170, {}, 60, 500},
                                      {"reduced_motion", CD_SETTING_TOGGLE, 0},
                                      {"show_shadow", CD_SETTING_TOGGLE, 1}})),
      impl_(std::make_unique<Impl>(context, settings)) {}

Instance::~Instance() {
    if (impl_->track) {
        impl_->track->watch.reset();
    }
    impl_->audio.reset();
    impl_->status.reset();
    impl_->updates.stop();
}

CdResult Instance::render(const CdFrame& frame) {
    auto& p = *impl_;
    p.updates.beginFrame();
    p.redraw.beginFrame();
    auto view =
        p.kind == Kind::OrbitScore ? View{} : spectrumView(p.kind, p.rhythm ? p.rhythm->spectrum() : p.spectrum);
    view.motionSeconds = p.motionSeconds;
    view.cycleStageColors = p.kind == Kind::StageLights && settings.at("cycle_colors").integer != 0;
    if (p.kind == Kind::Prism) {
        view.scalePrismToBeat = !p.frozen() && settings.at("beat_scale").integer != 0;
        p.track->updateClock(p.environment.snapshot().monotonic_ms);
    }
    return p.renderer.render(p.kind, view, frame, p.safe, p.rhythm ? &p.rhythm->frame() : nullptr, p.layoutRows,
                             p.track ? &p.track->caption : nullptr, p.layoutCells)
               ? CD_OK
               : CD_ERROR_INTERNAL;
}

void Instance::layoutChanged(const CdLayout& layout) {
    if (impl_->kind == Kind::Flaps || impl_->kind == Kind::Trail || impl_->kind == Kind::Zigzag ||
        impl_->kind == Kind::Bilateral) {
        impl_->layoutRows = layout.cell_count == 4 ? 1 : (layout.cell_count == 8 ? 2 : 0);
    }
    if (impl_->kind == Kind::Topography) {
        const auto n = layout.cell_count;
        impl_->layoutRows = n == 8 || n == 12 || n == 16 ? n / 4 : 0;
    }
    impl_->layoutCells = layout.cell_count;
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
    if (p.track) {
        p.track->watch.reset();
    }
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
    if (!paused) {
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
    impl_->configure(spectrumPalette(impl_->kind, cdsdk::widgetAppearance(settings)));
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
