#include "plugins/particle-fountains/Model.h"

#include <CyberCanvas/Physics2D.h>
#include <CyberCanvas/Types.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "plugins/particle-fountains/Choreography.h"

namespace fountains {
namespace {
namespace physics = cybercanvas::physics;
constexpr double kStep = 1. / kPhysicsHz;
constexpr double kGravity = 180;
constexpr double kPixelsPerMeter = 40;
constexpr double kFloor = 188;
constexpr double kLaunch = 184;
constexpr std::array<const char*, 18> kFolders{"column-4x2",  "fan-4x2",    "arches-4x2",  "wave-4x2",  "sweep-4x2",
                                               "duet-4x2",    "chase-4x2",  "blossom-4x2", "chase-8x2", "cluster-4x2",
                                               "orbit-4x2",   "weave-4x2",  "cluster-8x2", "orbit-8x2", "weave-8x2",
                                               "radiant-4x2", "chase-12x2", "spectrum-4x1"};
constexpr std::array<const char*, 18> kIds{
    "com.cyberdesktop.particles.fountain-column.4x2",  "com.cyberdesktop.particles.fountain-fan.4x2",
    "com.cyberdesktop.particles.fountain-arches.4x2",  "com.cyberdesktop.particles.fountain-wave.4x2",
    "com.cyberdesktop.particles.fountain-sweep.4x2",   "com.cyberdesktop.particles.fountain-duet.4x2",
    "com.cyberdesktop.particles.fountain-chase.4x2",   "com.cyberdesktop.particles.fountain-blossom.4x2",
    "com.cyberdesktop.particles.fountain-chase.8x2",   "com.cyberdesktop.particles.fountain-cluster.4x2",
    "com.cyberdesktop.particles.fountain-orbit.4x2",   "com.cyberdesktop.particles.fountain-weave.4x2",
    "com.cyberdesktop.particles.fountain-cluster.8x2", "com.cyberdesktop.particles.fountain-orbit.8x2",
    "com.cyberdesktop.particles.fountain-weave.8x2",   "com.cyberdesktop.particles.fountain-radiant.4x2",
    "com.cyberdesktop.particles.fountain-chase.12x2",  "com.cyberdesktop.particles.fountain-spectrum.4x1"};
constexpr std::array<const char*, 18> kNames{
    "细束喷泉", "扇形喷泉", "双弧喷泉", "波浪阵列", "摇摆水束", "双束对舞", "逐浪喷泉", "旋转花冠", "逐浪喷泉",
    "花簇喷泉", "回旋喷泉", "交织喷泉", "花簇喷泉", "回旋喷泉", "交织喷泉", "放射喷泉", "逐浪喷泉", "粒子柱状频谱"};

// Match lround's halfway-away-from-zero rule, including values just
// below half a unit, without two library calls per particle per frame.
int16_t packedMotion(double delta) {
    const double scaled = std::clamp(delta * 256, -32768., 32767.);
    const int whole = int(scaled);
    const double fraction = scaled - whole;
    return int16_t(whole + int(fraction >= .5) - int(fraction <= -.5));
}

struct Launch {
    cybercanvas::Point position, velocity;
    double flight = 0, maximumUp = 0;
};
}  // namespace

uint32_t spectrumColumnsForId(std::string_view id) {
    constexpr std::string_view prefix = "com.cyberdesktop.particles.fountain-spectrum.";
    if (!id.starts_with(prefix)) {
        return 63;
    }
    const auto suffix = id.substr(prefix.size());
    if (suffix == "4x1" || suffix == "4x2") {
        return 63;
    }
    if (suffix == "6x1" || suffix == "6x2") {
        return 95;
    }
    if (suffix == "8x1" || suffix == "8x2") {
        return 127;
    }
    if (suffix == "10x1" || suffix == "10x2") {
        return 159;
    }
    if (suffix == "12x1" || suffix == "12x2") {
        return 191;
    }
    throw std::invalid_argument("Unknown particle spectrum layout");
}

Kind kindForId(std::string_view id) {
    if (id.starts_with("com.cyberdesktop.particles.fountain-spectrum.")) {
        spectrumColumnsForId(id);
        return Kind::Spectrum;
    }
    for (size_t i = 0; i < kIds.size(); ++i) {
        if (id == kIds[i]) {
            return Kind(i);
        }
    }
    throw std::invalid_argument("Unknown particle fountain identity");
}

const char* pluginId(Kind kind) {
    return kIds.at(size_t(kind));
}

const char* folder(Kind kind) {
    return kFolders.at(size_t(kind));
}

const char* name(Kind kind) {
    return kNames.at(size_t(kind));
}

uint32_t baseParticleCount(Kind kind) {
    return kind == Kind::Spectrum ? 3200 : 4800;
}

uint32_t maximumBaseParticles(Kind kind) {
    if (compositionKind(kind) != kind || kind == Kind::ChaseUltraWide) {
        return 9600;
    }
    return (kind == Kind::ChaseWide || kind == Kind::Cluster || kind == Kind::Orbit || kind == Kind::Weave ||
            kind == Kind::Radiant)
               ? 9600
               : 4800;
}

uint32_t defaultParticleCount(Kind kind) {
    return baseParticleCount(kind) * 3 / 2;
}

float defaultParticleRadius(Kind kind) {
    return kind == Kind::Spectrum ? 2.f : 1.f;
}

uint32_t maximumParticles(Kind kind) {
    return maximumBaseParticles(kind) * 3;
}

bool validConfiguration(const Configuration& configuration) {
    return configuration.count >= 400 && configuration.count <= kMaximumParticles &&
           std::isfinite(configuration.radius) && configuration.radius >= .35f && configuration.radius <= 2.4f &&
           std::isfinite(configuration.speed) && configuration.speed >= .5f && configuration.speed <= 3.f &&
           configuration.musicReactive <= 1 && configuration.choreography <= 1 && configuration.beatSync <= 1 &&
           configuration.randomChoreography <= 1 && configuration.captureInterpolation <= 1 &&
           configuration.disableParked <= 1 && configuration.partitionPhysics <= 1 &&
           configuration.partitionBodies >= 96 && configuration.partitionBodies <= 1800 &&
           configuration.cachedBodies <= 1 && configuration.cachedPublication <= 1 &&
           configuration.spectrumColumns >= 63 && configuration.spectrumColumns <= kMaximumNozzles &&
           std::isfinite(configuration.choreographySpeed) && configuration.choreographySpeed >= .5f &&
           configuration.choreographySpeed <= 2;
}

struct Model::Impl {
    struct Drop {
        // Keep the fields written together during physics readback contiguous.
        cybercanvas::Point position, previous;
        double age = 0, landingAge = -1, verticalVelocity = 0;
        float radius = 0;
        bool live = false;
        uint8_t shard = 0, nozzle = 0;
        float accent = 0, pendingAccent = 0, spectrum = 0;
        uint16_t slot = 0;
        uint8_t firstBand = 0, lastBand = 0;
        double bandFraction = 0, mass = 0;
        double maximumUp = 0, impulseBudget = 0, impulseUsed = 0;
        double frequencyHz = 0, raw = 0, lastAccent = -1, lastAccentStrength = 0;
        physics::Body body;
        static_assert(kMaximumParticles <= UINT16_MAX);
    };

    Kind kind;
    Configuration configuration;

    struct PhysicsShard {
        std::unique_ptr<physics::World> world;
        physics::BodyBatch batch;
        std::vector<physics::Body> activeBodies;
        std::vector<uint32_t> activeSlots;
        std::vector<uint32_t> dropIndices;
        std::vector<uint64_t> liveMask;
        bool membershipChanged = true;
        std::vector<physics::IndexedForce> forces;
        std::vector<uint32_t> activeIndices;
        std::vector<physics::LinearState> linearStates;
    };

    std::vector<PhysicsShard> shards;
    std::vector<Drop> drops;
    uint64_t maximumPhysicsNs = 0, publicationNs = 0;
    Frame snapshot;
    uint32_t random = 0x71A39F5u;
    double accumulator = 0, time = 0, wallTime = 0;
    double gravity = kGravity, width = 320;
    std::array<double, kMaximumNozzles> columnLevels{}, columnPeaks{}, columnHolds{};
    PhraseClock clock;
    Choreographer director;
    std::array<NozzlePose, kMaximumNozzles> poses{};
    bool measure;
    bool suspended = false;
    bool particleStateDirty = true, accentStateDirty = true;
    Drive input{};
    bool rawValidForDrops = false;
    std::array<double, 63> bands{};
    double sinceInput = 1, energy = 0, pulse = 0;
    std::array<double, kMaximumNozzles> emission{}, durations{};
    std::array<size_t, kMaximumNozzles> cursors{};
    size_t nozzles = 1;
    uint64_t lastBeat = 0;

    Impl(Kind value, Configuration options, bool measure);
    double unit();
    Launch launch(size_t index);
    void spawn(size_t index, bool warm);
    void park(size_t index);
    void step();
    void publish();
    void mapFrequencies(uint32_t sampleRate);
    double maximumFlight() const;
    void arrange();
    void excite(Drop& drop, double strength);
    void impulse(Drop& drop, double velocityChange);
    void lift(Drop& drop, double requested);
};

void Model::Impl::impulse(Drop& drop, double velocityChange) {
    auto& shard = shards[drop.shard];
    const cybercanvas::Point value{0, drop.mass * velocityChange / kPixelsPerMeter};
    if (configuration.cachedBodies) {
        shard.batch.impulse(drop.slot, value);
    } else {
        shard.world->impulse(drop.body, value);
    }
}

void Model::Impl::lift(Drop& drop, double requested) {
    const double top =
        std::max(14 + double(drop.radius), kLaunch - drop.maximumUp * drop.maximumUp / (2 * gravity * .94));
    const double maximumUp = std::sqrt(2 * gravity * .94 * std::max(0., drop.position.y - top));
    const double available = std::max(0., maximumUp + drop.verticalVelocity);
    const double amount = std::min({requested, drop.impulseBudget, available});
    if (amount > 0) {
        impulse(drop, -amount);
        drop.impulseBudget -= amount;
        drop.impulseUsed += amount;
        drop.verticalVelocity -= amount;
    }
}

void Model::Impl::excite(Drop& drop, double strength) {
    if (!configuration.musicReactive || strength < .08 ||
        (time - drop.lastAccent < .075 * configuration.speed && strength <= drop.lastAccentStrength + .15)) {
        return;
    }
    drop.lastAccent = time;
    drop.lastAccentStrength = strength;
    const auto before = drop.accent;
    drop.accent = std::max(drop.accent, float(std::clamp(strength, 0., 1.)));
    accentStateDirty |= before != drop.accent;
    if (drop.live) {
        drop.pendingAccent = std::max(drop.pendingAccent, drop.accent);
        ++snapshot.onsets;
    }
}

double Model::Impl::maximumFlight() const {
    // Reserve enough pool slots for the tallest phrase, including its one-second landing tail.
    return 2 * std::sqrt(2 * gravity * (mainNozzleCount(kind) ? 168 : 154)) / gravity * 1.08;
}

void Model::Impl::arrange() {
    if (kind == Kind::Spectrum) {
        for (size_t i = 0; i < nozzles; ++i) {
            poses[i] = nozzlePose(kind, i, 0, false);
            poses[i].height = 6 + kSpectrumMaximumRise * (configuration.musicReactive ? columnLevels[i] : .72);
        }
        return;
    }
    director.advance(clock.phase(), configuration.randomChoreography != 0);
    for (size_t i = 0; i < nozzles; ++i) {
        poses[i] = configuration.choreography ? director.pose(i) : nozzlePose(kind, i, 0, false);
    }
}

void Model::Impl::mapFrequencies(uint32_t sampleRate) {
    rawValidForDrops = false;
    const double ceiling = std::min(16000., (sampleRate >= 1000 ? sampleRate : 48000) * .48);
    for (size_t i = 0; i < configuration.count; ++i) {
        auto& drop = drops[i];
        const double position =
            kind == Kind::Spectrum ? double(drop.nozzle) * 62 / double(nozzles - 1)
            : drop.frequencyHz > ceiling
                ? -1.
                : std::clamp(63 * std::log(drop.frequencyHz / 20) / std::log(ceiling / 20) - .5, 0., 62.);
        drop.firstBand = uint8_t(std::max(0., position));
        drop.lastBand = uint8_t(std::min(size_t(drop.firstBand) + 1, bands.size() - 1));
        drop.bandFraction = position - drop.firstBand;
    }
}

double Model::Impl::unit() {
    random ^= random << 13;
    random ^= random >> 17;
    random ^= random << 5;
    return double(random) / 4294967296.;
}

Launch Model::Impl::launch(size_t index) {
    const auto nozzle = index % nozzles;
    const auto& pose = poses[nozzle];
    Launch result{{pose.source, kLaunch}, {}, 0};
    const bool mainJet = nozzle >= nozzles - mainNozzleCount(kind);
    const double height = pose.height * (mainJet ? .985 + .015 * unit() : .94 + .06 * unit());
    const double up = std::sqrt(2 * gravity * height);
    const double destination = std::clamp(pose.target + (unit() - .5) * pose.spread, 20., width - 20);
    const double flight = 2 * up / gravity;
    result.position.x += (unit() - .5) * 1.2;
    result.velocity = {(destination - result.position.x) / flight, -up};
    if (kind == Kind::Spectrum) {
        result.position.x = pose.source + (unit() - .5) * 2.2;
        result.velocity.x = 0;
    }
    if (pose.fanHalfAngle > 0) {
        const double tilt = std::atan((pose.target - pose.source) / (4 * height));
        const double angle = std::clamp(tilt + (2 * unit() - 1) * pose.fanHalfAngle, -1.2, 1.2);
        // Sample both angle and speed: an angular outline alone leaves a hollow fan.
        const double speed = up * std::sqrt(.25 + .75 * unit());
        result.velocity = {speed * std::sin(angle), -speed * std::cos(angle)};
    }
    result.maximumUp = -result.velocity.y;
    if (configuration.musicReactive && kind != Kind::Spectrum) {
        const double scale = mainJet ? .97 + .03 * drops[index].spectrum : .70 + .27 * drops[index].spectrum;
        result.velocity.x *= scale;
        result.velocity.y *= scale;
    }
    result.flight = -2 * result.velocity.y / gravity;
    return result;
}

void Model::Impl::spawn(size_t index, bool warm) {
    auto& drop = drops[index];
    if (configuration.disableParked && !drop.live) {
        shards[drop.shard].world->enabled(drop.body, true);
    }
    auto& shard = shards[drop.shard];
    shard.membershipChanged = true;
    shard.liveMask[drop.slot / 64] |= uint64_t{1} << (drop.slot % 64);
    drop.live = true;
    const auto initial = launch(index);
    // Distribute births inside the fixed step to avoid rows of same-age dots.
    drop.age = warm ? unit() * initial.flight : unit() * kStep;
    drop.maximumUp = initial.maximumUp;
    drop.impulseBudget = std::max(0., initial.maximumUp + initial.velocity.y);
    drop.impulseUsed = 0;
    drop.pendingAccent = 0;
    drop.landingAge = -1;
    const double t = drop.age;
    const cybercanvas::Point position{initial.position.x + initial.velocity.x * t,
                                      initial.position.y + initial.velocity.y * t + .5 * gravity * t * t};
    const cybercanvas::Point velocity{initial.velocity.x, initial.velocity.y + gravity * t};
    drop.position = drop.previous = position;
    drop.verticalVelocity = velocity.y;
    shards[drop.shard].world->teleport(drop.body, {position.x / kPixelsPerMeter, position.y / kPixelsPerMeter});
    shards[drop.shard].world->velocity(drop.body, {velocity.x / kPixelsPerMeter, velocity.y / kPixelsPerMeter});
    if (!warm) {
        ++snapshot.recycled;
    }
}

void Model::Impl::park(size_t index) {
    auto& drop = drops[index];
    shards[drop.shard].membershipChanged = true;
    shards[drop.shard].liveMask[drop.slot / 64] &= ~(uint64_t{1} << (drop.slot % 64));
    drop.live = false;
    drop.position = {width / 2, kFloor - drop.radius - .2};
    if (configuration.disableParked) {
        shards[drop.shard].world->enabled(drop.body, false);
        return;
    }
    shards[drop.shard].world->teleport(drop.body,
                                       {drop.position.x / kPixelsPerMeter, drop.position.y / kPixelsPerMeter});
    shards[drop.shard].world->velocity(drop.body, {});
    shards[drop.shard].world->sleep(drop.body);
}

void Model::Impl::step() {
    particleStateDirty = true;
    for (auto& shard : shards) {
        shard.forces.clear();
    }
    time += kStep;
    wallTime += kStep / configuration.speed;
    clock.advance(kStep / configuration.speed, configuration.choreographySpeed,
                  configuration.beatSync && configuration.musicReactive);
    arrange();
    sinceInput += kStep;
    const double target = sinceInput <= .3 ? input.energy : 0;
    energy += (target - energy) * (1 - std::exp(-kStep / (target > energy ? .13 : .4)));
    if (energy < .001) {
        energy = 0;
    }
    pulse *= std::exp(-kStep / .24);
    if (pulse < .001) {
        pulse = 0;
    }
    const float accentDecay = float(std::exp(-kStep / (configuration.speed * .085)));
    std::array<double, kMaximumNozzles> levels{};
    std::array<size_t, kMaximumNozzles> live{};
    if (sinceInput <= .3) {
        std::copy(input.bands.begin(), input.bands.end(), bands.begin());
    } else {
        bands.fill(0);
    }
    if (kind == Kind::Spectrum) {
        for (size_t i = 0; i < nozzles; ++i) {
            const double position = double(i) * 62 / double(nozzles - 1);
            const auto first = size_t(position), last = std::min(first + 1, bands.size() - 1);
            columnLevels[i] = std::lerp(bands[first], bands[last], position - first);
            if (columnLevels[i] >= columnPeaks[i]) {
                columnPeaks[i] = columnLevels[i];
                columnHolds[i] = .12;
            } else if (columnHolds[i] > 0) {
                columnHolds[i] = std::max(0., columnHolds[i] - kStep);
            } else {
                columnPeaks[i] = std::max(columnLevels[i], columnPeaks[i] - kStep * .85);
            }
        }
        arrange();
    }
    for (size_t i = 0; i < configuration.count; ++i) {
        auto& drop = drops[i];
        const float before = drop.spectrum;
        drop.accent *= accentDecay;
        if (drop.accent < .003f) {
            drop.accent = 0;
        }
        if (drop.bandFraction < 0) {
            drop.spectrum = 0;
        } else {
            drop.spectrum =
                float(bands[drop.firstBand] * (1 - drop.bandFraction) + bands[drop.lastBand] * drop.bandFraction);
        }
        levels[drop.nozzle] += drop.spectrum;
        live[drop.nozzle] += drop.live ? 1 : 0;
        if (configuration.musicReactive && drop.live && drop.pendingAccent > 0) {
            const double strength = std::exchange(drop.pendingAccent, 0.f);
            if (drop.landingAge >= 0) {
                const double targetVelocity = -(24 + 44 * strength);
                const double change = std::min(0., targetVelocity - drop.verticalVelocity);
                impulse(drop, change);
                drop.verticalVelocity += change;
            } else if (drop.verticalVelocity < 0) {
                const double remaining = std::max(0., drop.maximumUp * .35 - drop.impulseUsed);
                drop.impulseBudget = std::min(remaining, drop.impulseBudget + drop.maximumUp * .18 * strength);
                lift(drop, drop.maximumUp * .3 * strength);
            } else {
                const double change = std::min(25., drop.maximumUp * .12) * strength;
                impulse(drop, change);
                drop.verticalVelocity += change;
            }
        }
        if (configuration.musicReactive && drop.live && drop.landingAge < 0 && drop.spectrum > .005f) {
            const double rise = std::max(0., double(drop.spectrum - before));
            if (rise > .001 && drop.verticalVelocity < 0 && drop.impulseBudget > 0) {
                lift(drop, drop.maximumUp * .45 * rise);
            }
            // Individual frequency-dependent lift; the maximum still preserves the original 6px envelope.
            const cybercanvas::Point force{0, -drop.mass * gravity / kPixelsPerMeter * .06 * drop.spectrum};
            if (configuration.cachedBodies) {
                shards[drop.shard].forces.push_back({drop.slot, force});
            } else {
                shards[drop.shard].world->force(drop.body, force);
            }
        }
    }
    for (size_t nozzle = 0; nozzle < nozzles; ++nozzle) {
        const size_t capacity = (configuration.count - 1 - nozzle) / nozzles + 1;
        const double strength =
            configuration.musicReactive
                ? std::clamp(levels[nozzle] / capacity + (kind == Kind::Spectrum ? 0 : pulse * .2), 0., 1.)
                : 1;
        const double population = kind == Kind::Spectrum ? .06 + .90 * strength : .74 + .22 * strength;
        const double targetCount = capacity * population * (.90 + .10 * poses[nozzle].flow);
        // Shorter/lower phrases recycle sooner. Fill their pool gradually instead of thinning them out
        // using the tallest phrase's lifetime, while reserving headroom for longer upcoming arcs.
        const double rate = targetCount / (durations[nozzle] + configuration.speed) +
                            3 * std::max(0., targetCount - double(live[nozzle]));
        emission[nozzle] += rate * kStep;
        size_t visited = 0;
        while (emission[nozzle] >= 1 && visited++ < capacity) {
            const auto index = cursors[nozzle];
            cursors[nozzle] = index + nozzles < configuration.count ? index + nozzles : nozzle;
            if (!drops[index].live) {
                spawn(index, false);
                emission[nozzle] -= 1;
            }
        }
        // Discard capacity backpressure instead of releasing it as a later packet.
        emission[nozzle] = std::min(emission[nozzle], 1.);
    }
    uint64_t physicsNs = 0;
    for (auto& shard : shards) {
        const auto physicsStarted =
            measure ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (configuration.cachedBodies) {
            shard.batch.forces(shard.forces);
        }
        shard.world->advance(kStep);
        if (measure) {
            physicsNs += uint64_t(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - physicsStarted)
                    .count());
        }
        // Consume this world's body states while its solver data is hot.
        // Changes to the active list during readback apply next step.
        if (std::exchange(shard.membershipChanged, false)) {
            shard.activeBodies.clear();
            shard.activeSlots.clear();
            shard.activeIndices.clear();
            // Slots follow creation order. Walk only live slots, preserving solver
            // readback order without another full scan of the particle structures.
            for (size_t word = 0; word < shard.liveMask.size(); ++word) {
                for (auto bits = shard.liveMask[word]; bits; bits &= bits - 1) {
                    const auto slot = uint32_t(word * 64 + std::countr_zero(bits));
                    const auto index = shard.dropIndices[slot];
                    if (configuration.cachedBodies) {
                        shard.activeSlots.push_back(slot);
                    } else {
                        shard.activeBodies.push_back(drops[index].body);
                    }
                    shard.activeIndices.push_back(index);
                }
            }
        }
        if (configuration.cachedBodies) {
            shard.batch.linearStates(shard.activeSlots, std::span(shard.linearStates.data(), shard.activeSlots.size()));
        } else {
            shard.world->linearStates(shard.activeBodies,
                                      std::span(shard.linearStates.data(), shard.activeBodies.size()));
        }
        for (size_t j = 0; j < shard.activeIndices.size(); ++j) {
            const size_t i = shard.activeIndices[j];
            auto& drop = drops[i];
            drop.age += kStep;
            const auto& state = shard.linearStates[j];
            drop.previous = drop.position;
            const double velocity = state.velocity.y * kPixelsPerMeter;
            const double predictedBottom = drop.position.y + std::max(0., drop.verticalVelocity) * kStep + drop.radius;
            if (drop.landingAge < 0 && drop.verticalVelocity > 0 && predictedBottom >= kFloor - .5 && velocity <= 0) {
                drop.landingAge = 0;
            } else if (drop.landingAge >= 0) {
                drop.landingAge += kStep / configuration.speed;
            }
            drop.verticalVelocity = velocity;
            drop.position = {state.position.x * kPixelsPerMeter, state.position.y * kPixelsPerMeter};
            const double margin = std::max(7., 6. + double(drop.radius) + .001);
            if (drop.landingAge >= 1 || (drop.landingAge < 0 && drop.age > 10 * configuration.speed) ||
                drop.position.x < margin || drop.position.x > width - margin || drop.position.y < margin ||
                drop.position.y > 191) {
                park(i);
            }
        }
    }
    maximumPhysicsNs = std::max(maximumPhysicsNs, physicsNs);
}

Model::Impl::Impl(Kind value, Configuration options, bool measureTimings)
    : kind(value),
      configuration(options),
      gravity(value == Kind::Spectrum ? 1200 : kGravity),
      director(value, options.choreographySeed),
      measure(measureTimings) {
    if (!validConfiguration(options) || options.count > maximumParticles(kind)) {
        throw std::invalid_argument("Invalid fountain configuration");
    }
    drops.resize(options.count);
    // Particle/particle contacts are forbidden by both masks. Isolate small
    // independent sets so Box2D never searches the full dense cloud for pairs.
    size_t shardCount = configuration.partitionPhysics
                            ? std::min(32u, (options.count + options.partitionBodies - 1) / options.partitionBodies)
                            : 1;
    nozzles = kind == Kind::Spectrum ? options.spectrumColumns : nozzleCount(kind);
    width = kind == Kind::Spectrum ? 40 + 600. * double(nozzles - 1) / 62 : sceneWidth(kind);
    snapshot.columnCount = uint32_t(nozzles);
    arrange();
    for (size_t i = 0; i < nozzles; ++i) {
        cursors[i] = i;
        durations[i] = maximumFlight();
    }
    // Leave room for three boundary shapes and an uneven nozzle distribution.
    constexpr size_t maximum = 8192 - 3 - kMaximumNozzles;
    const size_t minimum = (configuration.count + maximum - 1) / maximum;
    // Use the same partition sequence as the retry path, without constructing
    // and discarding batches that already exceed the shared world budget.
    const auto available = physics::World::availableSlots();
    while (shardCount > available && shardCount > minimum) {
        shardCount = std::max(minimum, shardCount / 2);
    }
    for (;;) {
        shards.resize(shardCount);
        std::vector<size_t> capacities(shardCount);
        for (size_t i = 0; i < configuration.count; ++i) {
            // Offset each generation so every jet is spread across all partitions.
            // i % shardCount alone aliases when nozzle and partition counts share a factor.
            drops[i].nozzle = uint8_t(i % nozzles);
            drops[i].shard = uint8_t((i / nozzles + drops[i].nozzle) % shards.size());
            ++capacities[drops[i].shard];
        }
        try {
            for (size_t i = 0; i < shards.size(); ++i) {
                auto& shard = shards[i];
                const size_t capacity = capacities[i];
                if (!configuration.cachedBodies) {
                    shard.activeBodies.reserve(capacity);
                }
                if (configuration.cachedBodies) {
                    shard.activeSlots.reserve(capacity);
                    shard.forces.reserve(capacity);
                }
                shard.activeIndices.reserve(capacity);
                shard.dropIndices.reserve(capacity);
                shard.liveMask.resize((capacity + 63) / 64);
                shard.linearStates.resize(capacity);
                shard.world = std::make_unique<physics::World>(
                    physics::WorldOptions{.gravity = {0, gravity / kPixelsPerMeter},
                                          .fixedStep = kStep,
                                          .substeps = 1,
                                          .maximumSteps = 1,
                                          .maximumBodies = capacity + 1,
                                          .maximumDynamicBodies = capacity,
                                          .maximumShapes = capacity + 3,
                                          .collectEvents = false,
                                          .measureTimings = measure,
                                          .captureInterpolation = configuration.captureInterpolation != 0});
                const auto ground = shard.world->createBody({.type = physics::BodyType::Static});
                const physics::Material boundary{.friction = .25, .restitution = .38, .category = 2, .mask = 1};
                shard.world->box(ground, {(width / 2 - 7) / kPixelsPerMeter, 2.5 / kPixelsPerMeter},
                                 {width / 2 / kPixelsPerMeter, (kFloor + 2.5) / kPixelsPerMeter}, 0, boundary);
                shard.world->box(ground, {1.5 / kPixelsPerMeter, 90 / kPixelsPerMeter},
                                 {7.5 / kPixelsPerMeter, 100 / kPixelsPerMeter}, 0, boundary);
                shard.world->box(ground, {1.5 / kPixelsPerMeter, 90 / kPixelsPerMeter},
                                 {(width - 7.5) / kPixelsPerMeter, 100 / kPixelsPerMeter}, 0, boundary);
            }
        } catch (const std::length_error&) {
            // World construction can reach Box2D's shared 128-world limit when
            // several instances coexist. Release this attempt and use fewer,
            // larger partitions; keep every particle and the same solver settings.
            shards.clear();
            if (shardCount <= minimum) {
                throw;
            }
            shardCount = std::max(minimum, shardCount / 2);
            continue;
        }
        break;
    }
    snapshot.count = configuration.count;
    snapshot.particles.resize(configuration.count);
    snapshot.width = uint32_t(std::lround(width));
    const physics::Material material{.density = 1, .friction = .1, .restitution = .38, .category = 1, .mask = 2};
    std::vector<std::vector<physics::Body>> handles(shards.size());
    if (configuration.cachedBodies) {
        for (size_t i = 0; i < shards.size(); ++i) {
            handles[i].reserve(shards[i].linearStates.size());
        }
    }
    for (size_t i = 0; i < configuration.count; ++i) {
        auto& drop = drops[i];
        const double frequencyFraction = std::fmod((double(i) + .5) * .6180339887498948, 1.);
        drop.frequencyHz =
            20 * std::pow(800., kind == Kind::Spectrum ? (double(i % nozzles) * 62 / double(nozzles - 1) + .5) / 63
                                                       : frequencyFraction);
        drop.radius = configuration.radius * float(.76 + .44 * unit());
        drop.mass = std::numbers::pi * std::pow(drop.radius / kPixelsPerMeter, 2);
        drop.body =
            shards[drop.shard].world->createBody({.position = {width / 2 / kPixelsPerMeter, kLaunch / kPixelsPerMeter},
                                                  .fixedRotation = true,
                                                  .sleepingAllowed = true});
        shards[drop.shard].world->circle(drop.body, {}, drop.radius / kPixelsPerMeter, material);
        drop.slot = uint16_t(shards[drop.shard].dropIndices.size());
        shards[drop.shard].dropIndices.push_back(uint32_t(i));
        if (configuration.cachedBodies) {
            handles[drop.shard].push_back(drop.body);
        }
        if (i >= size_t(configuration.count * .5)) {
            park(i);
        } else {
            spawn(i, true);
        }
    }
    if (configuration.cachedBodies) {
        for (size_t i = 0; i < shards.size(); ++i) {
            shards[i].batch = shards[i].world->bodyBatch(handles[i]);
        }
    }
    mapFrequencies(48000);
    publish();
}

void Model::Impl::publish() {
    if (kind == Kind::Spectrum) {
        for (size_t i = 0; i < nozzles; ++i) {
            snapshot.columnLevels[i] = float(columnLevels[i]);
            snapshot.columnPeaks[i] = float(columnPeaks[i]);
        }
    }
    snapshot.interpolation = float(std::clamp(accumulator / kStep, 0., 1.));
    snapshot.motionSpeed = configuration.speed;
    snapshot.lightPhase = float(std::fmod(clock.phase() / 16, 1.));
    snapshot.choreographyChanges = director.changes();
    snapshot.choreographyPattern = director.pattern();
    const bool particlesChanged = particleStateDirty || !configuration.cachedPublication;
    const bool accentsChanged = particlesChanged || accentStateDirty;
    if (particlesChanged) {
        snapshot.visible = 0;
    }
    if (accentsChanged) {
        snapshot.accented = 0;
        snapshot.accentMean = 0;
    }
    for (size_t i = 0; accentsChanged && i < configuration.count; ++i) {
        const auto& drop = drops[i];
        if (particlesChanged) {
            double fade = drop.landingAge <= .75 ? 1 : std::clamp((1 - drop.landingAge) / .25, 0., 1.);
            if (kind == Kind::Spectrum) {
                const double height =
                    6 + kSpectrumMaximumRise * (configuration.musicReactive ? columnLevels[drop.nozzle] : .72);
                fade *= std::clamp((height + 4 - (kLaunch - drop.position.y)) / 4, 0., 1.);
            }
            snapshot.particles[i] = {float(drop.position.x),
                                     float(drop.position.y),
                                     drop.radius,
                                     drop.live ? float(fade) : 0,
                                     float(drop.landingAge),
                                     float(drop.frequencyHz),
                                     drop.spectrum,
                                     drop.accent,
                                     packedMotion(drop.position.x - drop.previous.x),
                                     packedMotion(drop.position.y - drop.previous.y)};
            snapshot.visible += drop.live ? 1 : 0;
        } else {
            // Audio onsets can change accents between fixed physics steps.
            // Keep their immediate response without rebuilding unchanged poses.
            snapshot.particles[i].accent = drop.accent;
        }
        snapshot.accented += drop.live && drop.accent > .2f ? 1 : 0;
        snapshot.accentMean += drop.live ? drop.accent : 0;
    }
    if (particlesChanged) {
        snapshot.steps = 0;
        snapshot.physicsNs = 0;
        for (const auto& shard : shards) {
            const auto stats = shard.world->stats();
            snapshot.steps = std::max(snapshot.steps, stats.steps);
            snapshot.physicsNs += stats.advanceNanoseconds;
        }
    }
    snapshot.maximumPhysicsNs = maximumPhysicsNs;
    snapshot.energy = float(energy);
    snapshot.pulse = float(pulse);
    snapshot.active = true;
    if (accentsChanged) {
        snapshot.accentMean /= float(std::max(1u, snapshot.visible));
    }
    particleStateDirty = accentStateDirty = false;
}

Model::Model(Kind kind)
    : Model(kind, Configuration{.count = defaultParticleCount(kind), .radius = defaultParticleRadius(kind)}) {}

Model::Model(Kind kind, Configuration configuration, bool measure)
    : impl_(std::make_unique<Impl>(kind, configuration, measure)) {}

Model::~Model() = default;

void Model::configure(Configuration configuration) {
    if (!validConfiguration(configuration) || configuration.count > maximumParticles(impl_->kind)) {
        throw std::invalid_argument("Invalid fountain configuration");
    }
    auto& p = *impl_;
    if (configuration.spectrumColumns != p.configuration.spectrumColumns ||
        configuration.count != p.configuration.count || configuration.radius != p.configuration.radius ||
        configuration.captureInterpolation != p.configuration.captureInterpolation ||
        configuration.disableParked != p.configuration.disableParked ||
        configuration.partitionPhysics != p.configuration.partitionPhysics ||
        configuration.partitionBodies != p.configuration.partitionBodies ||
        configuration.cachedBodies != p.configuration.cachedBodies) {
        impl_ = std::make_unique<Impl>(p.kind, configuration, p.measure);
    } else {
        if (p.configuration.cachedPublication != configuration.cachedPublication) {
            p.configuration.cachedPublication = configuration.cachedPublication;
            p.particleStateDirty = true;
        }
        p.configuration.speed = configuration.speed;
        if (p.configuration.choreographySeed != configuration.choreographySeed) {
            p.director.reseed(configuration.choreographySeed);
        }
        p.configuration.choreographySeed = configuration.choreographySeed;
        p.configuration.randomChoreography = configuration.randomChoreography;
        p.configuration.choreography = configuration.choreography;
        p.configuration.choreographySpeed = configuration.choreographySpeed;
        p.configuration.beatSync = configuration.beatSync;
        if (configuration.musicReactive != p.configuration.musicReactive) {
            p.configuration.musicReactive = configuration.musicReactive;
            p.energy = p.pulse = 0;
            p.emission.fill(0);
            p.input = {};
            p.mapFrequencies(48000);
            p.bands.fill(0);
            p.sinceInput = 1;
            p.particleStateDirty = true;
            p.publish();
        }
    }
}

void Model::drive(const Drive& drive) {
    auto& p = *impl_;
    const auto level = [](float value) {
        return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
    };
    if (p.input.sampleRate != drive.sampleRate) {
        p.mapFrequencies(drive.sampleRate);
    }
    const auto& previousRaw = p.input.rawValid ? p.input.rawBands : p.input.bands;
    const bool sameRaw = p.rawValidForDrops && previousRaw == (drive.rawValid ? drive.rawBands : drive.bands);
    p.input = drive;
    p.input.energy = level(drive.energy);
    p.input.strength = level(drive.strength);
    for (auto& band : p.input.bands) {
        band = level(band);
    }
    for (auto& band : p.input.rawBands) {
        band = level(band);
    }
    p.sinceInput = 0;
    const bool beat = drive.beat && drive.beat != p.lastBeat && p.input.energy > .008f;
    // Repeated FFT packets have no rising bands. A new beat can still excite bass.
    if (sameRaw && !beat) {
        p.lastBeat = drive.beat;
        return;
    }
    p.rawValidForDrops = true;
    const auto& raw = p.input.rawValid ? p.input.rawBands : p.input.bands;
    for (size_t i = 0; i < p.configuration.count; ++i) {
        auto& drop = p.drops[i];
        double current = 0;
        if (drop.bandFraction >= 0) {
            current = raw[drop.firstBand] * (1 - drop.bandFraction) + raw[drop.lastBand] * drop.bandFraction;
        }
        const double increase = std::max(0., current - drop.raw);
        double strength = 0;
        if (increase > std::max(.0025, drop.raw * .22)) {
            strength = .55 * std::clamp(increase / std::max(.012, drop.raw * .5), 0., 1.);
        }
        if (beat && drop.frequencyHz < 280 && current > .003) {
            strength = std::max(strength, p.input.strength * std::clamp(current * 24, 0., 1.));
        }
        p.excite(drop, strength);
        drop.raw = current;
    }
    if (beat) {
        if (p.configuration.beatSync) {
            p.clock.beat(p.wallTime);
        }
        p.pulse = std::max(p.pulse, double(p.input.strength));
        ++p.snapshot.beats;
    }
    p.lastBeat = drive.beat;
}

void Model::advance(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0) {
        throw std::invalid_argument("Invalid fountain elapsed time");
    }
    auto& p = *impl_;
    if (p.suspended) {
        for (auto& shard : p.shards) {
            shard.world->paused(false);
        }
        p.suspended = false;
    }
    p.accumulator += std::min(seconds, .1) * p.configuration.speed;
    while (p.accumulator + 1e-10 >= kStep) {
        p.accumulator -= kStep;
        p.step();
    }
    if (!p.measure) {
        p.publish();
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    p.publish();
    p.publicationNs += uint64_t(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

uint64_t Model::publicationNanoseconds() const {
    return impl_->publicationNs;
}

void Model::suspend() {
    impl_->particleStateDirty = true;
    if (!impl_->suspended) {
        for (auto& shard : impl_->shards) {
            shard.world->paused(true);
        }
        impl_->suspended = true;
    }
    impl_->accumulator = 0;
    impl_->input = {};
    impl_->mapFrequencies(48000);
    impl_->bands.fill(0);
    impl_->columnLevels.fill(0);
    impl_->columnPeaks.fill(0);
    impl_->columnHolds.fill(0);
    impl_->energy = impl_->pulse = 0;
    impl_->emission.fill(0);
    impl_->sinceInput = 1;
    impl_->lastBeat = 0;
    impl_->clock.resetInput();
    for (auto& drop : impl_->drops) {
        drop.previous = drop.position;
        drop.raw = 0;
        drop.accent = drop.pendingAccent = 0;
        drop.lastAccent = -1;
    }
}

const Frame& Model::frame() const {
    return impl_->snapshot;
}

}  // namespace fountains
