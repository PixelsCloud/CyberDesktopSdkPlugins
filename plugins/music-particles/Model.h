#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "plugins/music-particles/AudioBands.h"

namespace cdsdk {
class BackgroundModel;
}

namespace musicparticles {
enum class Kind { Bounce, Vortex };

struct Drive {
    std::array<float, 6> bands{};
    float energy = 0, strength = 0;
    uint64_t beat = 0;
    std::array<float, kParticleBands> frequencies{};
};

struct Particle {
    float x = 0, y = 0, previousX = 0, previousY = 0, radius = 0;
    uint32_t color = 0;
    uint32_t band = 0;
    float energy = 0, pulse = 0, impact = 0;
};

struct Impact {
    float x = 0, y = 0, life = 0;
};

struct Paddle {
    float x = 0, y = 172;
};

struct Rotor {
    float x = 0, y = 124, angle = 0, pulse = 0;
};

struct Frame {
    std::array<Particle, 88> particles{};
    std::array<Paddle, 6> paddles{};
    std::array<Rotor, 3> rotors{};
    std::array<Impact, 8> impacts{};
    uint32_t count = 0, awake = 0, physicsBodies = 0;
    float beatPulse = 0;
    bool active = false;
    uint64_t steps = 0, physicsNs = 0, maximumPhysicsNs = 0;
    uint64_t particleHits = 0, wallHits = 0;
    uint64_t boosts = 0;
};

class Model final {
public:
    explicit Model(Kind kind, bool measure = false);
    ~Model();
    void drive(const Drive& value);
    void advance(double seconds);
    void suspend();
    Frame frame() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::shared_ptr<cdsdk::BackgroundModel> makeWorker(Kind kind);
}  // namespace musicparticles
