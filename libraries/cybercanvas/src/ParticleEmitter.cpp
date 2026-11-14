#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "CyberCanvas/Particles.h"

namespace cybercanvas {
struct ParticleEmitter::DrawBuffer {
    std::vector<ParticleView> views;
};

void ParticleEmitter::releaseDrawBuffer() {
    drawBuffer_.reset();
}

auto ParticleEmitter::draw(Canvas& canvas) const -> void {
    if (particles_.empty()) {
        canvas.particles({});
        return;
    }
    if (!drawBuffer_) {
        drawBuffer_ = std::make_unique<DrawBuffer>();
    }
    auto& views = drawBuffer_->views;
    views.clear();
    if (views.capacity() < particles_.size()) {
        views.reserve(std::min(size_t(settings_.maximum), std::max(particles_.size(), views.capacity() * 2)));
    }
    const auto alpha = accumulator_ / step_;
    for (const auto& particle : particles_) {
        views.push_back(sample(particle, alpha));
    }
    canvas.particles(views, settings_.atlas.get(), settings_.atlasCells);
}

ParticleEmitter::~ParticleEmitter() {
    if (dynamics_) {
        dynamics_->reset();
    }
}

ParticleEmitter::ParticleEmitter(ParticleSettings settings, std::unique_ptr<ParticleDynamics> dynamics)
    : settings_(std::move(settings)), random_(settings_.seed), dynamics_(std::move(dynamics)) {
    if (static_cast<unsigned>(settings_.shape) > 3 || static_cast<unsigned>(settings_.space) > 1 ||
        !settings_.maximum || settings_.maximum > 65536 || !settings_.atlasCells || settings_.atlasCells > 256 ||
        (settings_.atlas && settings_.atlas->width() % settings_.atlasCells)) {
        throw std::invalid_argument("Invalid particle capacity or atlas");
    }
    validate(settings_.rate, 0, 4096);
    validate(settings_.minimumLife, .01, 3600);
    validate(settings_.maximumLife, settings_.minimumLife, 3600);
    validate(settings_.minimumSpeed, 0, 10000);
    validate(settings_.maximumSpeed, settings_.minimumSpeed, 10000);
    validate(settings_.direction, -36000, 36000);
    validate(settings_.spread, 0, 360);
    point(settings_.gravity);
    validate(settings_.extent.width, 0, 100000);
    validate(settings_.extent.height, 0, 100000);
    if (settings_.size.duration() > 1 || settings_.opacity.duration() > 1 || settings_.colors.empty() ||
        settings_.colors.size() > 256 || settings_.colors.front().fraction != 0) {
        throw std::invalid_argument("Particle curves use normalized lifetime 0..1");
    }
    double previous = -1;
    for (const auto& key : settings_.colors) {
        validate(key.fraction, 0, 1);
        if (key.fraction <= previous) {
            throw std::invalid_argument("Invalid particle color curve");
        }
        previous = key.fraction;
    }
    particles_.reserve(settings_.maximum);
    winds_.reserve(settings_.maximum);
    motions_.reserve(settings_.maximum);
}
}  // namespace cybercanvas
