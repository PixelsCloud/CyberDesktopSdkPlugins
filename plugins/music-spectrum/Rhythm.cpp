#include "plugins/music-spectrum/Rhythm.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

#include "plugins/music-spectrum/View.h"
#include "plugins/redline-desk/PercussionAudio.h"
#include "plugins/widget-suite/Widget.h"

namespace musicspectrum {
struct Rhythm::Impl {
    explicit Impl(Kind source);
    Kind kind;
    redline::PercussionAudio detector;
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
    if (kind != Kind::Trail) {
        return;
    }
    if (frame.count == frame.marks.size()) {
        std::move(frame.marks.begin() + 1, frame.marks.end(), frame.marks.begin());
        --frame.count;
    }
    frame.marks[frame.count++] = {0, frame.strength[channel], channel};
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
    p.pending |= std::any_of(p.raw.input.begin(), p.raw.input.end(), [](float value) {
        return value > .0045f;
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
        if (mark.age < 2.6f) {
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
    p.detector.feed(p.pending ? std::span<const float>(p.pendingPeak) : std::span<const float>(p.raw.input),
                    p.sampleRate);
    p.pendingPeak.fill(0);
    p.pending = false;
    p.detector.advance(seconds, stale, gain, [&](unsigned channel, double strength) {
        p.strike(channel, strength);
    });
    constexpr std::array<double, 3> release{.16, .105, .06};
    const double scale = std::clamp(std::isfinite(releaseMs) ? releaseMs : 170., 60., 500.) / 170;
    for (size_t i = 0; i < frame.pulse.size(); ++i) {
        const double age = frame.age[i];
        frame.pulse[i] = float(frame.strength[i] * (age < .07 ? 1 : std::exp(-(age - .07) / (release[i] * scale))));
        if (frame.pulse[i] < .0005f) {
            frame.pulse[i] = 0;
        }
        changed |= p.kind != Kind::Trail && std::abs(frame.pulse[i] - previousPulse[i]) > .00005f;
    }
    const bool ringActive = p.kind == Kind::Drum && frame.strength[0] > 0 && frame.age[0] < .4f;
    return changed || previousHits != frame.hits || ringWasActive || ringActive;
}

bool Rhythm::active() const {
    const auto& p = *impl_;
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

const RhythmFrame& Rhythm::frame() const {
    return impl_->frame;
}
}  // namespace musicspectrum
