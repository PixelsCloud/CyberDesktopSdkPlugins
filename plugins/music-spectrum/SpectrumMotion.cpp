#include "plugins/music-spectrum/SpectrumMotion.h"

#include <CyberCanvas/Particles.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace musicspectrum {
namespace {
cybercanvas::ParticleSettings settings(unsigned seed, uint32_t tint, double direction) {
    cybercanvas::ParticleSettings p;
    p.seed = seed;
    p.maximum = 224;
    p.rate = 0;
    p.space = cybercanvas::ParticleSpace::World;
    p.minimumLife = .48;
    p.maximumLife = 1.22;
    p.minimumSpeed = 15;
    p.maximumSpeed = 63;
    p.direction = direction;
    p.spread = 82;
    p.gravity = {0, 12};
    p.size = cybercanvas::Keyframes<double>{{{0, 2.65}, {.28, 1.85}, {1, .55}}};
    p.opacity = cybercanvas::Keyframes<double>{{{0, .98}, {.38, .90}, {1, 0}}};
    p.colors = {{0, cdsdk::mixColor(tint, 0xffffffff, .68)}, {.32, tint}, {1, tint}};
    return p;
}
}  // namespace

struct SpectrumMotion::Stream {
    Stream(unsigned seed, uint32_t color, double direction);
    cybercanvas::ParticleEmitter emitter;
    uint32_t tint, random;
    double credit = 0;
};

SpectrumMotion::Stream::Stream(unsigned seed, uint32_t color, double direction)
    : emitter(settings(seed, color, direction)), tint(color), random(seed) {}

SpectrumMotion::SpectrumMotion() = default;
SpectrumMotion::~SpectrumMotion() = default;

const View& SpectrumMotion::advance(const View& input) {
    const double elapsed = input.motionSeconds - last_;
    delta_ = last_ < 0 ? 0. : std::clamp(elapsed, 0., .25);
    if (last_ < 0 || elapsed < 0 || elapsed > 1.5) {
        pose_ = input;
        velocity_.fill(0);
        for (auto& stream : streams_) {
            stream.reset();
        }
    }
    last_ = input.motionSeconds;
    pose_.count = input.count;
    pose_.motionSeconds = last_;
    pose_.peaks = input.peaks;
    const int steps = int(std::ceil(delta_ * 120));
    if (steps > 0) {
        const float dt = float(delta_ / steps);
        for (size_t i = 0; i < input.count; ++i) {
            float x = pose_.levels[i], v = velocity_[i];
            for (int j = 0; j < steps; ++j) {
                v += (575.f * (input.levels[i] - x) - 23.f * v) * dt;
                x += v * dt;
            }
            pose_.levels[i] = std::clamp(x, 0.f, 1.15f);
            velocity_[i] = v;
        }
    }
    return pose_;
}

void SpectrumMotion::sparks(cdsdk::Canvas& canvas, unsigned stream, std::span<const SparkSite> sites, uint32_t tint,
                            double direction, double activity) {
    auto& slot = streams_[stream];
    if (!slot || slot->tint != tint) {
        slot = std::make_unique<Stream>(17437 + stream * 967, tint, direction);
    }
    auto& s = *slot;
    s.emitter.advance(delta_);
    if (activity > .022 && !sites.empty()) {
        s.credit += delta_ * (31 + 125 * std::clamp(activity, 0., 1.));
        const unsigned count = unsigned(s.credit);
        s.credit -= count;
        for (unsigned n = 0; n < count; ++n) {
            // Prefer sounding parts of the contour without scanning the full rail per spark.
            const SparkSite* best = nullptr;
            for (int j = 0; j < 4; ++j) {
                s.random = s.random * 1664525u + 1013904223u;
                const auto& site = sites[(uint64_t(s.random) * sites.size()) >> 32];
                if (!best || site.energy > best->energy) {
                    best = &site;
                }
            }
            if (best->energy > .014) {
                s.emitter.origin(best->position);
                s.emitter.burst(1);
            }
        }
    }
    if (s.emitter.active()) {
        s.emitter.draw(canvas);
    }
}
}  // namespace musicspectrum
