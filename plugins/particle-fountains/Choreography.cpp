#include "plugins/particle-fountains/Choreography.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <stdexcept>

#include "plugins/particle-fountains/Model.h"

namespace fountains {
namespace {
NozzlePose flowerPose(size_t nozzle, double phase, double opening, double spread) {
    NozzlePose pose;
    pose.source = 132 + (56. / 6) * double(nozzle);
    if (nozzle == 3) {
        pose.target = 160 + 14 * std::sin(phase);
        pose.height = 126 + 24 * (.5 + .5 * std::cos(phase));
        pose.spread = 12;
    } else {
        const size_t petalIndex = nozzle < 3 ? nozzle : nozzle - 1;
        const double petal = phase * .65 + double(petalIndex) * 2 * std::numbers::pi / 6;
        pose.target = 160 + 126 * opening * std::cos(petal);
        pose.height = 56 + 92 * (.5 + .5 * std::sin(petal));
        pose.spread = spread;
    }
    return pose;
}

NozzlePose radiantPose(size_t nozzle, double phase, double opening, double pressure) {
    const double ray = (double(nozzle) - 4) / 4;
    NozzlePose pose;
    pose.source = 160;
    const double center = 160 + 90 * std::sin(phase * 1.05);
    const double reach = std::min({132 * opening, center - 24, 296 - center});
    pose.target = center + ray * reach;
    pose.height = 32 + 116 * (1 - std::pow(std::abs(ray), 1.1)) * pressure;
    pose.spread = 1.8;
    return pose;
}

NozzlePose mainFountainPose(double beats) {
    const double phase = beats * std::numbers::pi / 4;
    const double breath = .5 + .5 * std::cos(phase * .9);
    NozzlePose pose;
    pose.source = 320;
    pose.target = 320;
    pose.height = 164 + 4 * breath;
    pose.flow = .98 + .02 * breath;
    // Sample the full width at a shared high pressure, filling the tall crown's interior.
    pose.spread = 2 * (124 + 16 * std::sin(phase * .55));
    return pose;
}
}  // namespace

Kind compositionKind(Kind kind) {
    switch (kind) {
        case Kind::ClusterWide:
            return Kind::Cluster;
        case Kind::OrbitWide:
            return Kind::Orbit;
        case Kind::WeaveWide:
            return Kind::Weave;
        default:
            return kind;
    }
}

double sceneWidth(Kind kind) {
    if (kind == Kind::Spectrum) {
        return 640;
    }
    if (kind == Kind::ChaseUltraWide) {
        return 960;
    }
    return kind == Kind::ChaseWide || compositionKind(kind) != kind ? 640 : 320;
}

size_t mainNozzleCount(Kind kind) {
    return kind == Kind::ClusterWide || kind == Kind::WeaveWide ? 4 : 0;
}

size_t nozzleCount(Kind kind) {
    if (compositionKind(kind) != kind) {
        return 2 * nozzleCount(compositionKind(kind)) + mainNozzleCount(kind);
    }
    switch (kind) {
        case Kind::Spectrum:
            return 63;
        case Kind::ChaseUltraWide:
            return 25;
        case Kind::ChaseWide:
            return 17;
        case Kind::Cluster:
            return 7;
        case Kind::Orbit:
            return 5;
        case Kind::Weave:
            return 8;
        case Kind::Radiant:
        case Kind::Fan:
        case Kind::Chase:
            return 9;
        case Kind::Arches:
        case Kind::Duet:
            return 2;
        case Kind::Wave:
            return 7;
        case Kind::Blossom:
            return 5;
        default:
            return 1;
    }
}

double nozzleSource(Kind kind, size_t nozzle) {
    if (kind == Kind::Spectrum) {
        return 20 + 600. * double(nozzle) / 62;
    }
    const auto family = compositionKind(kind);
    if (family != kind) {
        const auto count = nozzleCount(family);
        if (nozzle >= 2 * count && mainNozzleCount(kind)) {
            return 320;
        }
        return 320 * double(nozzle / count) + nozzleSource(family, nozzle % count);
    }
    switch (kind) {
        case Kind::Arches:
            return nozzle ? 248 : 72;
        case Kind::Duet:
            return nozzle ? 218 : 102;
        case Kind::Cluster:
            return 132 + (56. / 6) * double(nozzle);
        case Kind::Orbit:
            return 40 + 60 * double(nozzle);
        case Kind::Weave: {
            constexpr std::array<double, 8> sources{46, 66, 106, 126, 194, 214, 254, 274};
            return sources.at(nozzle);
        }
        case Kind::Wave:
            return 28 + 44 * double(nozzle);
        case Kind::Chase:
            return 28 + 33 * double(nozzle);
        case Kind::ChaseWide:
            return 28 + 36.5 * double(nozzle);
        case Kind::ChaseUltraWide:
            return 28 + (904. / 24) * double(nozzle);
        default:
            return 160;
    }
}

NozzlePose nozzlePose(Kind kind, size_t nozzle, double beats, bool animated) {
    if (kind == Kind::Spectrum) {
        const double source = nozzleSource(kind, nozzle);
        return {.source = source, .target = source, .height = 6, .spread = 2.4};
    }
    const auto family = compositionKind(kind);
    if (family != kind) {
        const auto count = nozzleCount(family);
        if (nozzle >= 2 * count && mainNozzleCount(kind)) {
            return mainFountainPose(animated ? beats : 1.);
        }
        const double offset = 320 * double(nozzle / count);
        auto pose = nozzlePose(family, nozzle % count, beats + double(nozzle / count) * 4, animated);
        pose.source += offset;
        pose.target += offset;
        return pose;
    }
    const double phase =
        (animated ? beats : 1.) * std::numbers::pi / 4 + (kind == Kind::Weave ? double(nozzle % 2) * .6 : 0);
    const double sine = std::sin(phase), breath = .5 + .5 * std::cos(phase);
    NozzlePose pose;
    pose.source = nozzleSource(kind, nozzle);
    switch (kind) {
        case Kind::Radiant:
            pose = radiantPose(nozzle, phase, .40 + .60 * breath, .45 + .55 * breath);
            break;
        case Kind::Column:
            pose.target = 160 + 88 * sine;
            pose.height = 85 + 65 * breath;
            pose.spread = 16 + 12 * (1 - breath);
            break;
        case Kind::Fan: {
            const double leaf = (double(nozzle) - 4) / 4;
            pose.target = 160 + leaf * (65 + 65 * breath) + 18 * sine;
            pose.height = 46 + 100 * (1 - .5 * std::abs(leaf)) * (.6 + .4 * breath);
            pose.spread = 2;
            break;
        }
        case Kind::Arches:
            pose.target = nozzle ? 110 - 65 * sine : 210 + 65 * sine;
            pose.height = 68 + 78 * (.5 + .5 * std::cos(phase + double(nozzle) * .8));
            pose.spread = 4;
            break;
        case Kind::Wave: {
            const double wave = phase - double(nozzle) * .8;
            pose.target = pose.source + 34 * std::sin(wave * .5);
            pose.height = 36 + 112 * (.5 + .5 * std::sin(wave));
            pose.spread = 3;
            break;
        }
        case Kind::Sweep:
            pose.target = 160 + 128 * sine;
            pose.height = 55 + 92 * (.5 + .5 * std::cos(phase * 2));
            pose.spread = 1.8;
            break;
        case Kind::Duet:
            pose.target = 160 + (nozzle ? -1 : 1) * 125 * sine;
            pose.height = 62 + 84 * breath;
            pose.spread = 2.8;
            break;
        case Kind::Chase:
        case Kind::ChaseWide:
        case Kind::ChaseUltraWide: {
            const bool wide = kind != Kind::Chase;
            const bool ultra = kind == Kind::ChaseUltraWide;
            const double wave = phase * 2 - double(nozzle) * (ultra ? .27 : wide ? .4 : .65);
            pose.target = pose.source + (ultra ? 86 : wide ? 64 : 48) * std::sin(wave);
            pose.height = 32 + 116 * std::pow(.5 + .5 * std::cos(wave), 2);
            pose.spread = 2;
            pose.flow = .82 + .18 * (.5 + .5 * std::cos(wave));
            break;
        }
        case Kind::Blossom: {
            const double petal = phase + double(nozzle) * 2 * std::numbers::pi / 5;
            pose.target = 160 + 128 * std::cos(petal);
            pose.height = 50 + 96 * (.5 + .5 * std::sin(petal));
            pose.spread = 2.4;
            break;
        }
        case Kind::Cluster:
            pose = flowerPose(nozzle, phase, 1, 6);
            break;
        case Kind::Orbit: {
            const double petal = phase + double(nozzle) * 2 * std::numbers::pi / 5;
            pose.target = pose.source + 70 * std::cos(petal);
            pose.height = 50 + 96 * (.5 + .5 * std::sin(petal));
            pose.spread = 4;
            break;
        }
        case Kind::Weave: {
            const size_t bank = nozzle / 2;
            const bool left = bank < 2, outer = bank == 0 || bank == 3, lower = nozzle % 2 != 0;
            if (outer) {
                pose.target = left ? 232 + 38 * sine : 88 - 38 * sine;
                pose.height = (lower ? 60 : 80) + 66 * breath;
                pose.spread = 4;
            } else {
                pose.target = left ? 45 + 25 * sine : 275 - 25 * sine;
                pose.height = (lower ? 40 : 52) + (lower ? 86 : 96) * (.5 + (left ? .5 : -.5) * sine);
                pose.spread = 14;
            }
            break;
        }
    }
    pose.target = std::clamp(pose.target, 24., sceneWidth(kind) - 24);
    // Vary pressure as part of the phrase, without closing any nozzle.
    pose.flow *= .84 + .16 * (.5 + .5 * std::sin(phase * 2 - double(nozzle) * .35));
    return pose;
}

struct Choreographer::Impl {
    struct Cue {
        uint32_t pattern = 0;
        double offset = 0, rate = 1, amplitude = 1, height = 1, spacing = 1, direction = 1;
    };

    Kind kind;
    std::mt19937 random;
    Cue previous, current;
    std::array<uint32_t, 3> recent{8, 8, 8};
    std::array<NozzlePose, kMaximumNozzles> poses{};
    double start = 0, finish = 0, last = 0, randomMix = 0, flowerPhase = 0;
    uint64_t changes = 0;

    Impl(Kind kind, uint32_t seed);
    double unit();
    Cue choose();
    NozzlePose evaluate(const Cue& cue, size_t nozzle, double beats) const;
};

Choreographer::Impl::Impl(Kind value, uint32_t seed)
    : kind(value), random(seed ^ (0x9E3779B9u * (uint32_t(value) + 1))) {
    previous = choose();
    current = choose();
    finish = 8 + 4 * std::uniform_int_distribution<int>(0, 2)(random);
}

double Choreographer::Impl::unit() {
    return std::generate_canonical<double, 32>(random);
}

Choreographer::Impl::Cue Choreographer::Impl::choose() {
    std::array<uint32_t, 8> available{};
    size_t count = 0;
    for (uint32_t candidate = 0; candidate < available.size(); ++candidate) {
        if (std::find(recent.begin(), recent.end(), candidate) == recent.end()) {
            available[count++] = candidate;
        }
    }
    Cue cue;
    cue.pattern = available[std::uniform_int_distribution<size_t>(0, count - 1)(random)];
    recent[2] = recent[1];
    recent[1] = recent[0];
    recent[0] = cue.pattern;
    cue.offset = unit() * 16;
    cue.rate = .65 + .65 * unit();
    cue.amplitude = .72 + .28 * unit();
    cue.height = .86 + .14 * unit();
    cue.spacing = .65 + .85 * unit();
    cue.direction = unit() < .5 ? -1 : 1;
    return cue;
}

NozzlePose Choreographer::Impl::evaluate(const Cue& cue, size_t nozzle, double beats) const {
    const auto family = compositionKind(kind);
    const size_t count = nozzleCount(family);
    if (mainNozzleCount(kind) && nozzle >= 2 * count) {
        return mainFountainPose(beats * cue.rate * .85 + cue.offset * .25);
    }
    const size_t group = nozzle / count;
    const double offset = family != kind ? 320 * double(group) : 0;
    if (family != kind) {
        nozzle %= count;
    }
    const double width = sceneWidth(family), center = width / 2;
    const double lane = count > 1 ? 2 * double(nozzle) / double(count - 1) - 1 : 0;
    const double t = beats * cue.rate * cue.direction + cue.offset + double(group) * 4 +
                     (family == Kind::Weave ? double(nozzle % 2) * 1.2 : 0);
    const double phase = t * std::numbers::pi / 4;
    auto pose = nozzlePose(family, nozzle, t, true);
    const double reach = width * (count == 1 ? .40 : .18) * cue.amplitude;
    const double wave = phase - lane * 3.2 * cue.spacing;
    double target = pose.target, height = pose.height;
    switch (cue.pattern) {
        case 0:  // Broad sweep with a slower pressure envelope.
            target = pose.source + reach * std::sin(phase);
            height = 45 + 105 * (.5 + .5 * std::cos(phase * .7 + lane));
            break;
        case 1:  // Inward convergence and outward opening.
            target = center + lane * width * .40 * std::cos(phase) + reach * .6 * std::sin(phase);
            height = 50 + 98 * (.5 + .5 * std::sin(phase + lane * .5));
            break;
        case 2: {  // Neighboring jets answer one another.
            const double answer = phase + double(nozzle % 2) * std::numbers::pi;
            target = pose.source + reach * std::sin(answer);
            height = 38 + 110 * (.5 + .5 * std::cos(answer));
            break;
        }
        case 3:  // A traveling wave whose direction is chosen per phrase.
            target = pose.source + reach * std::sin(wave);
            height = 38 + 112 * (.5 + .5 * std::sin(wave + 1.2));
            break;
        case 4:  // A moving crossing point folds the array toward its center.
            target = center + (pose.source - center) * std::cos(phase) + reach * std::sin(phase * 1.5 + lane);
            height = 48 + 100 * (.5 + .5 * std::cos(phase - lane));
            break;
        case 5: {  // A ripple travels from the center toward both edges.
            const double ripple = phase - std::abs(lane) * 4 * cue.spacing;
            target = pose.source + reach * (.7 * lane * std::sin(ripple) + .3 * std::sin(phase));
            height = 36 + 114 * (.5 + .5 * std::cos(ripple));
            break;
        }
        case 6:  // Two frequencies interweave into braided jets.
            target = pose.source + reach * (.65 * std::sin(wave) + .35 * std::sin(phase * 1.7 + lane * 4));
            height = 42 + 106 * (.5 + .5 * std::cos(wave * 1.3));
            break;
        case 7:  // Linger at the ends of the sweep instead of a uniform pendulum.
            target = pose.source + reach * std::tanh(2 * std::sin(wave)) / std::tanh(2.);
            height = 46 + 104 * (.5 + .5 * std::sin(phase * .5 + lane * 2));
            break;
    }
    // Retain each fountain's own silhouette, nozzle geometry and spray width.
    pose.target = std::clamp(.25 * pose.target + .75 * target, 24., width - 24);
    pose.height = std::clamp((.25 * pose.height + .75 * height) * cue.height, 32., 150.);
    pose.spread *= .7 + .5 * cue.spacing;
    pose.flow = std::clamp(pose.flow * (.86 + .14 * (.5 + .5 * std::sin(wave))), .65, 1.);
    // The merged crossing fountain combines an inward bridge with outward wings.
    if (family == Kind::Weave) {
        const size_t bank = nozzle / 2;
        const bool left = bank < 2, outer = bank == 0 || bank == 3, lower = nozzle % 2 != 0;
        if (outer) {
            pose.target = (left ? 232 : 88) + 48 * std::tanh((target - center) / (width * .35));
            pose.height = (lower ? 60 : 80) + 70 * (pose.height - 32) / 118;
            pose.spread = 3 + cue.spacing;
        } else {
            const double opening = 58 + 26 * std::tanh((target - pose.source) / 90);
            const double lead = std::sin(phase * .85 + .4 * std::sin(phase * 1.4));
            pose.target = pose.source + (left ? -opening : opening);
            pose.height =
                .85 * ((lower ? 40 : 56) + (lower ? 80 : 92) * (.5 + (left ? .5 : -.5) * lead)) + .15 * pose.height;
            pose.spread = 10 + 6 * (.5 + .5 * std::cos(wave));
        }
    }
    if (family == Kind::Radiant) {
        const double opening = .38 + .62 * (.5 + .5 * std::sin(phase * .85));
        const double pressure = .45 + .55 * (.5 + .5 * std::cos(phase * 1.1));
        auto rays = radiantPose(nozzle, phase, opening, pressure);
        rays.flow = pose.flow;
        pose = rays;
    }
    pose.target = std::clamp(pose.target, 24., width - 24);
    pose.source += offset;
    pose.target += offset;
    return pose;
}

Choreographer::Choreographer(Kind kind, uint32_t seed) : impl_(std::make_unique<Impl>(kind, seed)) {}

Choreographer::~Choreographer() = default;

void Choreographer::reseed(uint32_t seed) {
    impl_ = std::make_unique<Impl>(impl_->kind, seed);
}

void Choreographer::advance(double beats, bool randomized) {
    auto& p = *impl_;
    const double elapsed = std::max(0., beats - p.last);
    p.last = beats;
    if (beats >= p.finish) {
        p.previous = p.current;
        p.current = p.choose();
        p.start = beats;
        p.finish = beats + 8 + 4 * std::uniform_int_distribution<int>(0, 2)(p.random);
        ++p.changes;
    }
    p.randomMix += ((randomized ? 1. : 0.) - p.randomMix) * (1 - std::exp(-elapsed / 1.2));
    if (!randomized && p.randomMix < .00001) {
        p.randomMix = 0;
        p.flowerPhase = beats * std::numbers::pi / 4;
        for (size_t i = 0; i < nozzleCount(p.kind); ++i) {
            p.poses[i] = nozzlePose(p.kind, i, beats, true);
        }
        return;
    }
    const double progress = std::clamp((beats - p.start) / 3, 0., 1.);
    const double blend = progress * progress * progress * (progress * (6 * progress - 15) + 10);
    const double rotation = p.previous.rate * p.previous.direction +
                            (p.current.rate * p.current.direction - p.previous.rate * p.previous.direction) * blend;
    p.flowerPhase += elapsed * std::numbers::pi / 4 * (1 + (rotation - 1) * p.randomMix);
    for (size_t i = 0; i < nozzleCount(p.kind); ++i) {
        const auto old = p.evaluate(p.previous, i, beats), next = p.evaluate(p.current, i, beats);
        auto pose = nozzlePose(p.kind, i, beats, true);
        const auto mix = [&](double base, double before, double after) {
            return base + ((before + (after - before) * blend) - base) * p.randomMix;
        };
        pose.target = mix(pose.target, old.target, next.target);
        pose.height = mix(pose.height, old.height, next.height);
        pose.spread = mix(pose.spread, old.spread, next.spread);
        pose.flow = mix(pose.flow, old.flow, next.flow);
        pose.fanHalfAngle = mix(pose.fanHalfAngle, old.fanHalfAngle, next.fanHalfAngle);
        if (compositionKind(p.kind) == Kind::Cluster && i < nozzleCount(p.kind) - mainNozzleCount(p.kind)) {
            // Blend pressure and rotation rate, never two opposing petal positions:
            // Cartesian crossfading can collapse a flower into a central column.
            const size_t group = i / 7;
            const double phase = p.flowerPhase + double(group) * std::numbers::pi;
            const double opening = 1 - p.randomMix * .18 * (.5 + .5 * std::sin(phase * .45));
            const double spacing = p.previous.spacing + (p.current.spacing - p.previous.spacing) * blend;
            auto flower = flowerPose(i % 7, phase, opening, 6 + p.randomMix * (2 * spacing - 1));
            flower.source += 320 * double(group);
            flower.target += 320 * double(group);
            flower.flow = pose.flow;
            pose = flower;
        }
        p.poses[i] = pose;
    }
}

const NozzlePose& Choreographer::pose(size_t nozzle) const {
    return impl_->poses.at(nozzle);
}

uint32_t Choreographer::pattern() const {
    return impl_->current.pattern;
}

uint64_t Choreographer::changes() const {
    return impl_->changes;
}

void PhraseClock::advance(double seconds, double speed, bool synchronize) {
    elapsed_ += seconds;
    const double target = synchronize && lastBeat_ >= 0 && elapsed_ - lastBeat_ < 2 ? target_ : 120;
    tempo_ += std::clamp(target - tempo_, -12 * seconds, 12 * seconds);
    // Phase-lock gradually: a detected onset must never teleport a moving nozzle.
    const double adjust = synchronize ? correction_ * (1 - std::exp(-seconds * 2)) : 0;
    correction_ -= adjust;
    phase_ += seconds * tempo_ / 60 * speed + adjust;
}

void PhraseClock::beat(double seconds) {
    if (lastBeat_ >= 0 && seconds - lastBeat_ < .24) {
        return;
    }
    if (lastBeat_ >= 0 && seconds - lastBeat_ <= 1.2) {
        intervals_[cursor_] = seconds - lastBeat_;
        cursor_ = (cursor_ + 1) % intervals_.size();
        count_ = std::min(count_ + 1, intervals_.size());
        auto sorted = intervals_;
        std::sort(sorted.begin(), sorted.begin() + count_);
        target_ = std::clamp(60 / sorted[count_ / 2], 60., 200.);
        correction_ = std::clamp(std::round(phase_) - phase_, -.18, .18);
    }
    lastBeat_ = seconds;
}

void PhraseClock::resetInput() {
    lastBeat_ = -1;
    count_ = cursor_ = 0;
    correction_ = 0;
}

double PhraseClock::phase() const {
    return phase_;
}

double PhraseClock::tempo() const {
    return tempo_;
}
}  // namespace fountains
