#include "plugins/luminous-fibers/Model.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <random>

#include "plugins/widget-suite/Widget.h"

namespace luminousfibers {
namespace {
constexpr double kStep = 1. / 120;

double randomValue(uint32_t seed) {
    seed ^= seed >> 16;
    seed *= 0x7feb352d;
    seed ^= seed >> 15;
    seed *= 0x846ca68b;
    seed ^= seed >> 16;
    return double(seed) / 4294967295.;
}

struct Strand {
    double root = 0, base = 0, height = 0, lean = 0, curl = 0;
    double growth = 0, speed = 0, response = 0;
    uint64_t generation = 0;
    size_t identity = 0;
};
}  // namespace

struct Model::Impl {
    widgetplugin::Spectrum spectrum;
    std::array<Strand, kFibers> strands{};
    std::array<double, kBands> attacks{}, pulses{};
    Frame output;
    double accumulator = 0;
    Impl();
    void publish();
    bool active() const;
};

Model::Impl::Impl() {
    // Permanent frequency identities and curved routes. Only their revealed
    // length advances; an audio release never pulls a tip back toward its root.
    std::array<size_t, kFibers> assignment{};
    std::iota(assignment.begin(), assignment.end(), size_t(0));
    std::mt19937 random(0x71F1B3u);
    std::shuffle(assignment.begin(), assignment.end(), random);
    for (size_t i = 0; i < kFibers; ++i) {
        auto& strand = strands[i];
        strand.identity = i;
        strand.root = 14 + randomValue(uint32_t(i * 31 + 117)) * 612;
        strand.base = 386 - randomValue(uint32_t(i * 23 + 9)) * 7;
        strand.height = 190 + 150 * std::pow(randomValue(uint32_t(i * 41 + 71)), .75);
        strand.lean = 12 + 40 * randomValue(uint32_t(i * 19 + 211));
        strand.curl = 5 + 7 * randomValue(uint32_t(i * 17 + 193));
        strand.growth = .10 + .78 * randomValue(uint32_t(i * 13 + 1021));
        strand.speed = (.17 + .10 * double(assignment[i] % kBands) / (kBands - 1)) *
                       (.55 + 1.10 * randomValue(uint32_t(i * 11 + 101)));
        strand.response = .65 + .75 * randomValue(uint32_t(i * 47 + 31));
    }
    std::sort(strands.begin(), strands.end(), [](const Strand& a, const Strand& b) {
        return randomValue(uint32_t(a.identity * 29 + 41)) < randomValue(uint32_t(b.identity * 29 + 41));
    });
    for (size_t i = 0; i < kFibers; ++i) {
        auto& fiber = output.fibers[i];
        const auto id = uint32_t(strands[i].identity);
        fiber.band = uint32_t(assignment[id] % kBands);
        fiber.depth = float(.18 + .82 * double(i) / (kFibers - 1));
        const auto tone = uint32_t(randomValue(id * 43 + 37) * 20);
        fiber.tint = tone < 13 ? tone % 3 : (tone < 17 ? 3 : (tone < 19 ? 4 : 5));
        fiber.width = 1.55f + 1.40f * fiber.depth + float(.30 * randomValue(id * 53 + 17));
        fiber.tipScale = .40f + .55f * fiber.depth;
        const auto& strand = strands[i];
        const double phase = randomValue(id * 13 + 211) * 2 * std::numbers::pi;
        const double frequency = (2 + 1.5 * randomValue(id * 37 + 7)) * 2 * std::numbers::pi;
        const auto route = [&](double t) {
            const double wave = std::sin(t * frequency + phase);
            return strand.root + strand.lean * t + strand.curl * std::sin(std::numbers::pi * t) * wave;
        };
        const auto slope = [&](double t) {
            return strand.lean +
                   strand.curl * (std::numbers::pi * std::cos(std::numbers::pi * t) * std::sin(t * frequency + phase) +
                                  frequency * std::sin(std::numbers::pi * t) * std::cos(t * frequency + phase));
        };
        const auto point = [&](double x, double t) {
            return cybercanvas::Point{std::clamp(x, 14., 626.), strand.base - strand.height * t};
        };
        fiber.curve[0] = point(route(0), 0);
        // Joined Hermite cubics retain a continuous tangent through small
        // directional changes. Routes are generated only once, never per tick.
        for (size_t section = 0; section < kCurveSections; ++section) {
            const double a = double(section) / kCurveSections, b = double(section + 1) / kCurveSections;
            const double third = (b - a) / 3;
            fiber.curve[1 + section * 3] = point(route(a) + slope(a) * third, a + third);
            fiber.curve[2 + section * 3] = point(route(b) - slope(b) * third, b - third);
            fiber.curve[3 + section * 3] = point(route(b), b);
        }
    }
    publish();
}

void Model::Impl::publish() {
    for (size_t i = 0; i < kFibers; ++i) {
        auto& fiber = output.fibers[i];
        const auto& strand = strands[i];
        const double progress = std::min(strand.growth, 1.);
        const size_t section = std::min(size_t(progress * kCurveSections), kCurveSections - 1);
        const double t = progress * kCurveSections - section, u = 1 - t;
        const auto* p = fiber.curve.data() + section * 3;
        fiber.tip = {u * u * u * p[0].x + 3 * u * u * t * p[1].x + 3 * u * t * t * p[2].x + t * t * t * p[3].x,
                     strand.base - strand.height * progress};
        fiber.tip.x = std::clamp(fiber.tip.x, 14., 626.);
        const auto smooth = [](double value) {
            value = std::clamp(value, 0., 1.);
            return value * value * (3 - 2 * value);
        };
        // Fade out at the upper end before restarting at the root. No visible
        // descending/retracting phase and no jump from a lit tip to the bottom.
        fiber.visibility = float(smooth(strand.growth / .22) * (1 - smooth((strand.growth - .82) / .20)));
        fiber.growth = strand.growth;
        fiber.generation = strand.generation;
        fiber.energy = spectrum.level[fiber.band];
        fiber.light = float(std::clamp(pulses[fiber.band] * strand.response, 0., 1.));
    }
    ++output.revision;
}

bool Model::Impl::active() const {
    const auto present = [](float value) {
        return value > .0005f;
    };
    return std::any_of(spectrum.input.begin(), spectrum.input.end(), present) ||
           std::any_of(spectrum.level.begin(), spectrum.level.end(), present) ||
           std::any_of(attacks.begin(), attacks.end(),
                       [](double value) {
                           return value > .001;
                       }) ||
           std::any_of(pulses.begin(), pulses.end(), [](double value) {
               return value != 0;
           });
}

Model::Model() : impl_(std::make_unique<Impl>()) {}

Model::~Model() = default;

void Model::feed(std::span<const float> samples) {
    auto& p = *impl_;
    const auto previous = p.spectrum.input;
    p.spectrum.feed(samples.data(), uint32_t(samples.size()));
    for (size_t i = 0; i < kBands; ++i) {
        // Latch a short rise until the next visual tick; a later zero callback
        // cannot erase an onset. Held levels do not manufacture new attacks.
        // Relative per-band flux keeps quiet high-frequency transients visible
        // even when gain has saturated the display envelope of louder bands.
        const double rise = double(p.spectrum.input[i] - previous[i]) / std::max(.08, double(previous[i]));
        p.attacks[i] = std::max(p.attacks[i], std::clamp(rise - .035, 0., 1.));
    }
}

void Model::resetInput() {
    impl_->spectrum.input.fill(0);
    impl_->attacks.fill(0);
}

bool Model::advance(double seconds, bool stale, double gain, double releaseMs) {
    if (!std::isfinite(seconds) || seconds <= 0 || !std::isfinite(gain) || !std::isfinite(releaseMs)) {
        return false;
    }
    auto& p = *impl_;
    if (stale) {
        resetInput();
    }
    if (!p.active()) {
        p.accumulator = 0;
        return false;
    }
    p.accumulator += std::min(seconds, .1);
    const double pulseDecay = std::exp(-kStep / .075);
    bool changed = false;
    while (p.accumulator + 1e-10 >= kStep) {
        p.accumulator = std::max(0., p.accumulator - kStep);
        p.spectrum.advance(float(kStep), stale, std::clamp(gain, .25, 5.), std::clamp(releaseMs, 60., 600.));
        for (size_t band = 0; band < kBands; ++band) {
            p.pulses[band] = std::max(p.pulses[band] * pulseDecay, std::min(1., p.attacks[band] * gain));
            if (p.pulses[band] < .001) {
                p.pulses[band] = 0;
            }
        }
        for (size_t i = 0; i < kFibers; ++i) {
            auto& strand = p.strands[i];
            const auto& fiber = p.output.fibers[i];
            const double energy = p.spectrum.level[fiber.band];
            // Held tones creep forward; a local onset gives its own randomly
            // assigned strands a short, much faster growth burst. No shared beat.
            const double drive = .22 * energy * energy + 2.2 * p.pulses[fiber.band] * strand.response;
            strand.growth += kStep * strand.speed * drive;
            if (strand.growth >= 1.12) {
                strand.growth -= 1.12;
                ++strand.generation;
            }
        }
        p.attacks.fill(0);
        changed = true;
    }
    if (changed) {
        p.publish();
    }
    return changed;
}

bool Model::active() const {
    return impl_->active();
}

const Frame& Model::frame() const {
    return impl_->output;
}
}  // namespace luminousfibers
