#include "plugins/music-particles/Model.h"

#include <CyberCanvas/Physics2D.h>
#include <CyberCanvas/Types.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numbers>

#include "plugins/music-particles/RotorGeometry.h"

namespace musicparticles {
namespace {
namespace physics = cybercanvas::physics;
constexpr double kStep = 1. / 120;
constexpr std::array<uint32_t, 4> kColors{0x2B65F4FF, 0x6391FAFF, 0xA1BDFCFF, 0x4478F7FF};

float level(float value) {
    return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0;
}
}  // namespace

struct Model::Impl {
    Kind kind;
    std::unique_ptr<physics::World> world;
    std::array<physics::Body, 88> particles{};
    std::array<physics::Shape, kParticleBands> particleShapes{};
    std::array<double, 88> radii{};
    std::array<physics::Body, 6> paddles{};
    std::array<physics::Body, 3> rotors{};
    std::array<double, 3> rotorPulses{};
    std::array<double, 88> rotorCooldowns{};
    std::array<cybercanvas::Point, 88> previous{};
    std::array<double, kParticleBands> hitLight{};
    std::array<Impact, 8> impacts{};
    uint64_t particleHits = 0, wallHits = 0;
    uint64_t boosts = 0;
    size_t count;
    Drive input{};
    std::array<double, kParticleBands> bandPulses{}, attacks{}, cooldowns{};
    uint64_t lastBeat = 0;
    double accumulator = 0, pulse = 0, sinceInput = 1;
    Impl(Kind value, bool measure);
    void step();
    void collectHits();
    void rotorContacts();
};

Model::Impl::Impl(Kind value, bool measure) : kind(value), count(value == Kind::Vortex ? kParticleBands : 88) {
    world = std::make_unique<physics::World>(physics::WorldOptions{.gravity = {0, kind == Kind::Vortex ? 0 : 4.2},
                                                                   .fixedStep = kStep,
                                                                   .substeps = 4,
                                                                   .maximumSteps = 1,
                                                                   .maximumBodies = 150,
                                                                   .maximumDynamicBodies = 100,
                                                                   .maximumShapes = 220,
                                                                   .collectEvents = true,
                                                                   .measureTimings = measure});
    if (kind == Kind::Vortex) {
        const auto enclosure = world->createBody({.type = physics::BodyType::Static});
        const physics::Material material{.density = 1, .friction = .06, .restitution = .88};
        for (int i = 0; i < 40; ++i) {
            const double a = i * 2 * std::numbers::pi / 40, b = (i + 1) * 2 * std::numbers::pi / 40;
            world->capsule(enclosure, {.8 + .60 * std::cos(a), 1 + .60 * std::sin(a)},
                           {.8 + .60 * std::cos(b), 1 + .60 * std::sin(b)}, .012, material);
        }
        world->circle(enclosure, {.8, 1}, .08, material);
        constexpr std::array<size_t, 4> ringCounts{8, 12, 18, 26};
        constexpr std::array<double, 4> ringRadii{16, 27, 39, 51};
        size_t ring = 0, start = 0;
        for (size_t i = 0; i < count; ++i) {
            if (i == start + ringCounts[ring]) {
                start += ringCounts[ring++];
            }
            radii[i] = 3.1 + (i % 4) * .4;
            const double angle = (double(i - start) + .5 * double(ring % 2)) * 2 * std::numbers::pi / ringCounts[ring];
            const cybercanvas::Point position{.8 + ringRadii[ring] * std::cos(angle) / 100,
                                              1 + ringRadii[ring] * std::sin(angle) / 100};
            particles[i] =
                world->createBody({.position = position, .linearDamping = .45, .angularDamping = .5, .bullet = true});
            particleShapes[i] = world->circle(particles[i], {}, radii[i] / 100, material);
            previous[i] = position;
        }
        return;
    }
    const auto walls = world->createBody({.type = physics::BodyType::Static});
    const physics::Material material{.density = 1, .friction = .14, .restitution = .72};
    world->box(walls, {.025, .78}, {.18, 1}, 0, material);
    world->box(walls, {.025, .78}, {3.02, 1}, 0, material);
    world->box(walls, {1.45, .025}, {1.6, .23}, 0, material);
    world->box(walls, {1.45, .025}, {1.6, 1.78}, 0, material);
    for (size_t i = 0; i < paddles.size(); ++i) {
        paddles[i] =
            world->createBody({.type = physics::BodyType::Kinematic, .position = {.36 + double(i) * .496, 1.72}});
        world->box(paddles[i], {.205, .022}, {}, 0, material);
    }
    for (size_t i = 0; i < rotors.size(); ++i) {
        rotors[i] = world->createBody({.type = physics::BodyType::Kinematic,
                                       .position = {.72 + double(i) * .88, 1.24},
                                       .angle = double(i) * .35});
        world->circle(rotors[i], {}, kRotorHubRadius, material);
        for (size_t blade = 0; blade < 4; ++blade) {
            const double angle = double(blade) * std::numbers::pi / 2;
            for (const auto& triangle : rotorBladeMesh()) {
                std::array<cybercanvas::Point, 3> vertices{};
                for (size_t point = 0; point < vertices.size(); ++point) {
                    const auto v = triangle[point];
                    vertices[point] = {v.x * std::cos(angle) - v.y * std::sin(angle),
                                       v.x * std::sin(angle) + v.y * std::cos(angle)};
                }
                world->polygon(rotors[i], vertices, material);
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        radii[i] = 2.7 + (i % 4) * .3;
        const cybercanvas::Point position{.29 + (i % 22) * .126, 1.46 + (i / 22) * .067};
        particles[i] =
            world->createBody({.position = position, .linearDamping = .12, .angularDamping = .5, .bullet = true});
        world->circle(particles[i], {}, radii[i] / 100, material);
        previous[i] = position;
    }
}

void Model::Impl::step() {
    const bool sound = sinceInput <= .25 && input.energy > .003;
    if (!sound) {
        input.energy = 0;
        input.bands.fill(0);
    }
    if (kind == Kind::Bounce) {
        for (size_t i = 0; i < paddles.size(); ++i) {
            const auto state = world->state(paddles[i]);
            const double distance = 1.72 - .045 * input.bands[i] - state.position.y;
            world->velocity(paddles[i], {0, std::abs(distance) < .0003 ? 0 : std::clamp(distance * 18, -.8, .8)});
        }
        for (size_t i = 0; i < rotors.size(); ++i) {
            const auto state = world->state(rotors[i]);
            const double energy = (input.bands[i * 2] + input.bands[i * 2 + 1]) * .5;
            const double direction = i % 2 ? 1 : -1;
            const double target = energy > .01 ? direction * (1.1 + 5.5 * energy) : 0;
            const double speed = state.angularVelocity + (target - state.angularVelocity) * (1 - std::exp(-14 * kStep));
            world->velocity(rotors[i], {}, std::abs(speed) < .002 ? 0 : speed);
        }
        for (auto& light : rotorPulses) {
            light *= std::exp(-kStep / .12);
            if (light < .005) {
                light = 0;
            }
        }
    }
    const bool kick = sound && input.beat != lastBeat;
    lastBeat = input.beat;
    if (kick) {
        pulse = input.strength;
    }
    const bool bandSound =
        sinceInput <= .25 && std::any_of(input.frequencies.begin(), input.frequencies.end(), [](float value) {
            return value > .003f;
        });
    for (auto& impact : impacts) {
        impact.life = std::max(0.f, impact.life - float(kStep / .16));
    }
    for (size_t i = 0; i < count; ++i) {
        if (kind == Kind::Bounce) {
            rotorCooldowns[i] = std::max(0., rotorCooldowns[i] - kStep);
        }
        if (kind == Kind::Vortex) {
            // Audio excites only this fixed band. Box2D contacts transfer the
            // resulting momentum to other particles without changing identities.
            hitLight[i] = std::max(0., hitLight[i] - kStep / .18);
            const double energy = sinceInput <= .25 ? input.frequencies[i] : 0;
            cooldowns[i] = std::max(0., cooldowns[i] - kStep);
            const double strength = sinceInput <= .25 && cooldowns[i] == 0 ? std::min(1., attacks[i] * 3) : 0;
            attacks[i] = 0;
            if (strength > 0) {
                bandPulses[i] = strength;
                cooldowns[i] = .075;
            }
            const auto state = world->state(particles[i]);
            const double mass = std::numbers::pi * std::pow(radii[i] / 100, 2);
            const double dx = state.position.x - .8, dy = state.position.y - 1;
            const double radius = std::max(.04, std::hypot(dx, dy));
            const double spin = (i / 8) % 2 == 0 ? 1. : -1.;
            if (strength > 0) {
                const double radial = i % 3 == 0 ? -.6 : .8;
                const double amount = 1.8 * strength;
                world->impulse(particles[i], {mass * amount * (radial * dx - spin * .85 * dy) / radius,
                                              mass * amount * (radial * dy + spin * .85 * dx) / radius});
            }
            if (energy > .003) {
                const double normal = (.38 - radius) * 2 * energy;
                const double tangent = spin * (.12 + .55 * energy) * energy;
                world->force(particles[i], {mass * (normal * dx - tangent * dy) / radius,
                                            mass * (normal * dy + tangent * dx) / radius});
            } else if (!bandSound && state.awake) {
                world->force(particles[i], {-mass * 1.6 * state.velocity.x, -mass * 1.6 * state.velocity.y});
            }
            const double speed = std::hypot(state.velocity.x, state.velocity.y);
            if (speed > 2.2) {
                world->velocity(particles[i], {state.velocity.x * 2.2 / speed, state.velocity.y * 2.2 / speed});
            }
            bandPulses[i] *= std::exp(-kStep / .11);
            if (bandPulses[i] < .005) {
                bandPulses[i] = 0;
            }
        } else if (kick) {
            const auto state = world->state(particles[i]);
            if (state.position.y <= 1.30) {
                continue;
            }
            const double mass = std::numbers::pi * std::pow(radii[i] / 100, 2);
            const int zone = std::clamp(int((state.position.x - .15) / 2.9 * 6), 0, 5);
            const double strength = input.strength * (.45 + .55 * input.bands[size_t(zone)]);
            const double amount = (1.6 + 1.4 * (.5 + .5 * std::sin(i * .8 + input.beat * 1.1))) * strength;
            world->impulse(particles[i], {mass * .24 * std::sin(i * 12.3) * strength, -mass * amount});
        }
    }
    world->advance(kStep);
    if (kind == Kind::Vortex) {
        collectHits();
    } else {
        rotorContacts();
    }
    pulse *= std::exp(-kStep / (kind == Kind::Vortex ? .11 : .14));
    if (pulse < .005) {
        pulse = 0;
    }
    sinceInput += kStep;
}

void Model::Impl::rotorContacts() {
    // Rotating kinematic blade shapes transfer momentum through Box2D. A
    // bounded extra lift is allowed only on a real upward-sweeping contact.
    for (const auto& event : world->events()) {
        if ((event.kind != physics::EventKind::ContactBegin && event.kind != physics::EventKind::Hit) ||
            sinceInput > .25 || input.energy <= .003) {
            continue;
        }
        const auto first = world->owner(event.first), second = world->owner(event.second);
        for (size_t rotor = 0; rotor < rotors.size(); ++rotor) {
            if (first != rotors[rotor] && second != rotors[rotor]) {
                continue;
            }
            const auto body = first == rotors[rotor] ? second : first;
            const auto particle = std::find(particles.begin(), particles.begin() + count, body);
            if (particle == particles.begin() + count) {
                continue;
            }
            const auto index = size_t(particle - particles.begin());
            const auto state = world->state(body), hub = world->state(rotors[rotor]);
            const double energy = (input.bands[rotor * 2] + input.bands[rotor * 2 + 1]) * .5;
            const double upwardSweep = hub.angularVelocity * (state.position.x - hub.position.x);
            if (energy <= .01 || rotorCooldowns[index] > 0 || upwardSweep >= -.05 ||
                state.position.y > hub.position.y + .10) {
                continue;
            }
            const double target = -(1.65 + .85 * energy);
            const double delta = std::clamp(target - state.velocity.y, -1.8, 0.);
            if (delta < -.001) {
                const double mass = std::numbers::pi * std::pow(radii[index] / 100, 2);
                world->impulse(body, {0, mass * delta});
                rotorPulses[rotor] = 1;
                rotorCooldowns[index] = .12;
                ++boosts;
            }
        }
    }
    world->discardEvents();
}

void Model::Impl::collectHits() {
    for (const auto& event : world->events()) {
        if (event.kind != physics::EventKind::Hit) {
            continue;
        }
        unsigned participants = 0;
        const double light = std::clamp(event.speed / 2, .35, 1.);
        for (size_t i = 0; i < count; ++i) {
            if (particleShapes[i].id == event.first.id || particleShapes[i].id == event.second.id) {
                hitLight[i] = std::max(hitLight[i], light);
                ++participants;
            }
        }
        if (participants == 2) {
            ++particleHits;
        } else if (participants == 1) {
            ++wallHits;
        }
        const auto slot = std::min_element(impacts.begin(), impacts.end(), [](const Impact& a, const Impact& b) {
            return a.life < b.life;
        });
        *slot = {float(event.point.x * 100), float(event.point.y * 100), 1};
    }
    world->discardEvents();
}

Model::Model(Kind kind, bool measure) : impl_(std::make_unique<Impl>(kind, measure)) {}

Model::~Model() = default;

void Model::drive(const Drive& value) {
    auto& p = *impl_;
    const auto previous = p.sinceInput > .25 ? std::array<float, kParticleBands>{} : p.input.frequencies;
    p.input = value;
    p.input.energy = level(value.energy);
    p.input.strength = level(value.strength);
    for (auto& band : p.input.bands) {
        band = level(band);
    }
    for (size_t i = 0; i < kParticleBands; ++i) {
        auto& energy = p.input.frequencies[i];
        energy = level(energy);
        p.attacks[i] = std::max(p.attacks[i], frequencyAttack(previous[i], energy));
    }
    p.sinceInput = 0;
}

void Model::advance(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0) {
        return;
    }
    auto& p = *impl_;
    for (size_t i = 0; i < p.count; ++i) {
        p.previous[i] = p.world->state(p.particles[i]).position;
    }
    p.accumulator += std::min(seconds, .1);
    while (p.accumulator + 1e-10 >= kStep) {
        p.accumulator = std::max(0., p.accumulator - kStep);
        p.step();
    }
}

void Model::suspend() {
    auto& p = *impl_;
    p.input = {};
    p.pulse = p.accumulator = 0;
    p.sinceInput = 1;
    p.lastBeat = 0;
    p.bandPulses.fill(0);
    p.attacks.fill(0);
    p.cooldowns.fill(0);
    p.hitLight.fill(0);
    p.impacts = {};
    p.rotorPulses.fill(0);
    p.rotorCooldowns.fill(0);
    if (p.kind == Kind::Bounce) {
        for (const auto body : p.paddles) {
            p.world->velocity(body, {});
        }
        for (const auto body : p.rotors) {
            p.world->velocity(body, {}, 0);
        }
    }
}

Frame Model::frame() const {
    const auto& p = *impl_;
    Frame result;
    result.count = uint32_t(p.count);
    const auto stats = p.world->stats();
    result.steps = stats.steps;
    result.physicsBodies = uint32_t(stats.bodies);
    result.awake = uint32_t(stats.awakeBodies);
    result.physicsNs = stats.advanceNanoseconds;
    result.maximumPhysicsNs = stats.maximumAdvanceNanoseconds;
    result.beatPulse = p.kind == Kind::Vortex ? float(p.pulse) : 0;
    result.active = p.world->active() || result.beatPulse > 0;
    result.impacts = p.impacts;
    result.particleHits = p.particleHits;
    result.wallHits = p.wallHits;
    result.boosts = p.boosts;
    // An idle host delivers commands with elapsed=0. Keep one future tick
    // scheduled so new audio can apply its forces and wake the sleeping world.
    if (p.sinceInput <= .25) {
        result.active |= p.input.energy > .003;
        if (p.kind == Kind::Vortex) {
            result.active |= std::any_of(p.input.frequencies.begin(), p.input.frequencies.end(), [](float value) {
                return value > .003f;
            });
            result.active |= std::any_of(p.attacks.begin(), p.attacks.end(), [](double value) {
                return value > 0;
            });
        }
    }
    if (p.kind == Kind::Vortex) {
        result.active |= std::any_of(p.hitLight.begin(), p.hitLight.end(), [](double value) {
            return value > 0;
        });
        result.active |= std::any_of(p.bandPulses.begin(), p.bandPulses.end(), [](double value) {
            return value > 0;
        });
    }
    for (size_t i = 0; i < p.count; ++i) {
        const auto position = p.world->state(p.particles[i]).position;
        result.particles[i] = {float(position.x * 100),      float(position.y * 100), float(p.previous[i].x * 100),
                               float(p.previous[i].y * 100), float(p.radii[i]),       kColors[i % kColors.size()]};
        if (p.kind == Kind::Vortex) {
            result.particles[i].band = uint32_t(i);
            result.particles[i].energy = p.sinceInput <= .25 ? p.input.frequencies[i] : 0;
            result.particles[i].pulse = float(p.bandPulses[i]);
            result.particles[i].impact = float(p.hitLight[i]);
        }
    }
    if (p.kind == Kind::Bounce) {
        for (size_t i = 0; i < p.paddles.size(); ++i) {
            const auto position = p.world->state(p.paddles[i]).position;
            result.paddles[i] = {float(position.x * 100), float(position.y * 100)};
        }
    }
    if (p.kind == Kind::Bounce) {
        for (size_t i = 0; i < p.rotors.size(); ++i) {
            const auto state = p.world->state(p.rotors[i]);
            result.rotors[i] = {float(state.position.x * 100), float(state.position.y * 100),
                                float(std::remainder(state.angle, 2 * std::numbers::pi)), float(p.rotorPulses[i])};
        }
    }
    return result;
}
}  // namespace musicparticles
