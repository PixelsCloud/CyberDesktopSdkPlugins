#include "plugins/music-spectrum/Rhythm.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

#include "plugins/beat-machine/PercussionAudio.h"
#include "plugins/music-spectrum/View.h"
#include "plugins/widget-suite/Widget.h"

namespace musicspectrum {
struct Rhythm::Impl {
    explicit Impl(Kind source);
    Kind kind;
    beatmachine::PercussionAudio detector;
    widgetplugin::Spectrum raw;
    std::array<float, 63> pendingPeak{};
    RhythmFrame frame;
    uint32_t sampleRate = 48000;
    bool pending = false;
    void strike(unsigned channel, double strength);
};

Rhythm::Impl::Impl(Kind source) : kind(source) {}

void Rhythm::Impl::strike(unsigned channel, double strength) {
    frame.age[channel] = 0;
    frame.strength[channel] = float(std::clamp(strength, 0., 1.));
    ++frame.hits[channel];
    if (kind == Kind::Topography) {
        if (channel == 2 || (frame.count && frame.marks[frame.count - 1].age < .54f)) {
            return;
        }
    } else if (kind != Kind::Trail) {
        return;
    }
    if (frame.count == frame.marks.size()) {
        std::move(frame.marks.begin() + 1, frame.marks.end(), frame.marks.begin());
        --frame.count;
    }
    frame.marks[frame.count++] = {0, frame.strength[channel], channel, frame.hits[channel]};
}

Rhythm::Rhythm(Kind kind) : impl_(std::make_unique<Impl>(kind)) {}

Rhythm::~Rhythm() = default;

void Rhythm::feed(std::span<const float> values, uint32_t sampleRate) {
    auto& p = *impl_;
    p.raw.feed(values.data(), uint32_t(values.size()));
    p.sampleRate = sampleRate >= 1000 ? sampleRate : 48000;
    for (size_t i = 0; i < p.pendingPeak.size(); ++i) {
        p.pendingPeak[i] = std::max(p.pendingPeak[i], p.raw.input[i]);
    }
    const float threshold = p.kind == Kind::Prism ? .0005f : .0045f;
    p.pending |= std::any_of(p.raw.input.begin(), p.raw.input.end(), [threshold](float value) {
        return value > threshold;
    });
}

bool Rhythm::advance(double seconds, bool stale, double gain, double releaseMs) {
    if (!std::isfinite(seconds) || seconds <= 0) {
        return false;
    }
    auto& p = *impl_;
    auto& frame = p.frame;
    seconds = std::min(seconds, .1);
    const auto previousPulse = frame.pulse;
    const auto previousHits = frame.hits;
    const bool ringWasActive = p.kind == Kind::Drum && frame.strength[0] > 0 && frame.age[0] < .4f;
    bool changed = frame.count > 0;
    for (auto& age : frame.age) {
        age = std::min(10.f, age + float(seconds));
    }
    size_t count = 0;
    for (size_t i = 0; i < frame.count; ++i) {
        auto mark = frame.marks[i];
        mark.age += float(seconds);
        if (mark.age < (p.kind == Kind::Topography ? kTopographyWaveSeconds : 2.6f)) {
            frame.marks[count++] = mark;
        }
    }
    frame.count = count;
    // Lock transient maxima before display smoothing. A later zero callback
    // cannot erase an onset queued between two visual ticks.
    if (stale) {
        p.raw.input.fill(0);
        p.pendingPeak.fill(0);
        p.pending = false;
    }
    if (p.kind == Kind::Topography || p.kind == Kind::StageLights || p.kind == Kind::NeonEars ||
        p.kind == Kind::LightTunnel || p.kind == Kind::CarnivalOrb || p.kind == Kind::EchoPortal) {
        changed |= p.raw.advance(float(seconds), stale, gain, releaseMs);
    }
    if (p.kind == Kind::Prism) {
        const auto latest = p.raw.input;
        if (p.pending) {
            p.raw.input = p.pendingPeak;
        }
        changed |=
            p.raw.advance(float(seconds), stale, gain, releaseMs, widgetplugin::Spectrum::PeakMotion::ResponsiveRing);
        p.raw.input = latest;
    }
    p.detector.feed(p.pending ? std::span<const float>(p.pendingPeak) : std::span<const float>(p.raw.input),
                    p.sampleRate);
    p.pendingPeak.fill(0);
    p.pending = false;
    p.detector.advance(seconds, stale, gain, [&](unsigned channel, double strength) {
        p.strike(channel, strength);
    });
    constexpr std::array<double, 3> release{.16, .105, .06};
    const bool prism = p.kind == Kind::Prism;
    const double scale = std::clamp(std::isfinite(releaseMs) ? releaseMs : 170., 60., 500.) / 170;
    for (size_t i = 0; i < frame.pulse.size(); ++i) {
        const double age = frame.age[i];
        const double hold = prism ? .018 : .07;
        const double tail = release[i] * scale * (prism ? .67 : 1.);
        frame.pulse[i] = float(frame.strength[i] * std::exp(-std::max(0., age - hold) / tail));
        if (frame.pulse[i] < .0005f) {
            frame.pulse[i] = 0;
        }
        changed |= p.kind != Kind::Trail && std::abs(frame.pulse[i] - previousPulse[i]) > .00005f;
    }
    if (p.kind == Kind::StageLights && active()) {
        frame.stagePhase += seconds * (.19 + .71 * frame.pulse[0] + .27 * frame.pulse[1]);
    }
    const bool ringActive = p.kind == Kind::Drum && frame.strength[0] > 0 && frame.age[0] < .4f;
    return changed || previousHits != frame.hits || ringWasActive || ringActive;
}

bool Rhythm::active() const {
    const auto& p = *impl_;
    if (p.kind == Kind::Prism && std::any_of(p.raw.peak.begin(), p.raw.peak.end(), [](float v) {
            return v > 0;
        })) {
        return true;
    }
    if ((p.kind == Kind::Topography || p.kind == Kind::StageLights || p.kind == Kind::NeonEars ||
         p.kind == Kind::LightTunnel || p.kind == Kind::CarnivalOrb || p.kind == Kind::EchoPortal) &&
        (std::any_of(p.raw.input.begin(), p.raw.input.end(),
                     [](float v) {
                         return v > .0005f;
                     }) ||
         std::any_of(p.raw.peak.begin(), p.raw.peak.end(), [](float v) {
             return v > .0005f;
         }))) {
        return true;
    }
    if (p.kind == Kind::Trail) {
        return p.pending || p.detector.active() || p.frame.count > 0;
    }
    return p.pending || p.detector.active() || p.frame.count > 0 ||
           std::any_of(p.frame.pulse.begin(), p.frame.pulse.end(),
                       [](float value) {
                           return value > 0;
                       }) ||
           (p.kind == Kind::Drum && p.frame.strength[0] > 0 && p.frame.age[0] < .4f);
}

void Rhythm::resetInput() {
    impl_->pending = false;
    impl_->pendingPeak.fill(0);
    impl_->raw.input.fill(0);
    impl_->detector.clear();
}

const widgetplugin::Spectrum& Rhythm::spectrum() const {
    return impl_->raw;
}

const RhythmFrame& Rhythm::frame() const {
    return impl_->frame;
}
}  // namespace musicspectrum
