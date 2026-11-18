#include "plugins/neon-orbit/Model.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "plugins/beat-machine/AudioMotion.h"

namespace neonorbit {
struct Model::Impl {
    struct Flight {
        double age = -1, direction = 0, velocity = 0, spin = 0, phase = 0, depth = 0;
        size_t frequency = 0;
    };

    State state;
    std::array<float, 63> input{};
    std::array<Flight, 64> flights{};
    beatmachine::AudioMotion audio;
    double births = 0;
    uint32_t random = 0x75BF291u;
    size_t cursor = 0;

    double unit();
    void particles(double delta, unsigned limit);
};

double Model::Impl::unit() {
    random ^= random << 13;
    random ^= random >> 17;
    random ^= random << 5;
    return double(random) / 4294967296.;
}

void Model::Impl::particles(double delta, unsigned limit) {
    limit = std::clamp(limit, 8u, unsigned(flights.size()));
    births = std::min(8., births + delta * limit / 4.5 * (.85 + .3 * state.bass + .6 * state.pulse));
    for (size_t i = limit; i < flights.size(); ++i) {
        flights[i].age = -1;
        state.triangles[i].opacity = 0;
    }
    while (births >= 1) {
        births -= 1;
        for (unsigned probe = 0; probe < limit; ++probe) {
            const auto slot = cursor++ % limit;
            auto& flight = flights[slot];
            if (flight.age < 0) {
                flight = {0,
                          unit() * 2 * std::numbers::pi,
                          12 + 14 * unit() + 5 * state.pulse,
                          (unit() - .5) * 2.4,
                          unit() * 2 * std::numbers::pi,
                          .6 + .5 * unit(),
                          size_t(unit() * 63)};
                break;
            }
        }
    }
    for (size_t i = 0; i < limit; ++i) {
        auto& flight = flights[i];
        auto& triangle = state.triangles[i];
        triangle.opacity = 0;
        if (flight.age < 0) {
            continue;
        }
        flight.age += delta;
        const double age = flight.age;
        const double distance = flight.velocity * age * (1 + age * .10);
        const double direction = flight.direction + .06 * std::sin(age * .7 + flight.phase);
        triangle.x = 160 + std::cos(direction) * distance;
        triangle.y = 80 + std::sin(direction) * distance * .75;
        triangle.size = (1.2 + age * age * .58) * flight.depth;
        triangle.angle = flight.phase + age * flight.spin;
        triangle.tilt = .2 + .8 * std::abs(std::cos(age * .7 + flight.phase));
        const double edge = std::min({triangle.x, 320 - triangle.x, triangle.y, 142 - triangle.y});
        triangle.opacity = std::clamp(age / .12, 0., 1.) * std::clamp((4.8 - age) / 1.1, 0., 1.) *
                           std::clamp(edge / 16, 0., 1.) * (.58 + .42 * state.bands[flight.frequency]);
        if (age > 4.8 || edge < 0) {
            flight.age = -1;
            triangle.opacity = 0;
        }
    }
}

Model::Model() : impl_(std::make_unique<Impl>()) {}

Model::~Model() = default;

void Model::feed(std::span<const float> bands, uint32_t sampleRate) {
    auto& p = *impl_;
    p.input.fill(0);
    // Host FFT deliveries contain normalized bands and use rate/channels = 0;
    // they are not raw PCM and do not require a sampling rate to be valid.
    if ((sampleRate != 0 && sampleRate < 1000) || bands.empty()) {
        p.audio.clear();
        return;
    }
    std::array<float, 63> clean{};
    for (size_t i = 0; i < std::min(bands.size(), clean.size()); ++i) {
        clean[i] = std::isfinite(bands[i]) ? std::clamp(bands[i], 0.f, 1.f) : 0;
    }
    p.audio.feed(clean, sampleRate);
    // The host already supplies logarithmic 20Hz..16kHz bands. Preserve them.
    p.input = clean;
}

void Model::advance(double seconds, bool stale, double gain, double speed, unsigned triangles) {
    if (!std::isfinite(seconds) || seconds <= 0) {
        return;
    }
    auto& p = *impl_;
    const double dt = std::min(seconds, .1);
    p.state.seconds += dt * speed;
    p.audio.advance(dt, stale, gain);
    const auto& signal = p.audio.signal();
    p.state.bass = signal.bass;
    p.state.high = signal.high;
    p.state.pulse *= std::exp(-dt / .17);
    if (signal.beat != p.state.beats) {
        p.state.pulse = std::max(p.state.pulse, signal.strength);
        p.state.beats = signal.beat;
    }
    for (size_t i = 0; i < p.input.size(); ++i) {
        const double raw = stale ? 0 : p.input[i];
        p.state.bands[i] = raw < .002 ? 0 : float(std::pow(-std::expm1(-raw * gain * 4), 1.2));
        const double driven = raw < .002 ? 0 : raw * gain;
        // Use a gradual gain curve for bar length. At the maximum gain of 5,
        // only a full-scale band reaches the full length.
        p.state.barBands[i] = float(driven / (1 + .8 * driven));
    }
    p.particles(dt * speed, triangles);
}

void Model::clearInput() {
    impl_->input.fill(0);
    impl_->audio.clear();
    impl_->state.bands.fill(0);
    impl_->state.barBands.fill(0);
    impl_->state.bass = impl_->state.high = impl_->state.pulse = 0;
    impl_->state.beats = 0;
}

const State& Model::state() const {
    return impl_->state;
}
}  // namespace neonorbit
