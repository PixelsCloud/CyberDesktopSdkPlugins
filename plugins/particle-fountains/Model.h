#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace cdsdk {
class BackgroundModel;
}

namespace fountains {
enum class Kind {
    Column,
    Fan,
    Arches,
    Wave,
    Sweep,
    Duet,
    Chase,
    Blossom,
    ChaseWide,
    Cluster,
    Orbit,
    Weave,
    ClusterWide,
    OrbitWide,
    WeaveWide,
    Radiant,
    ChaseUltraWide,
    Spectrum
};
constexpr uint32_t kMaximumParticles = 28800;
constexpr uint32_t kMaximumNozzles = 191;
constexpr uint32_t kPhysicsHz = 50;
constexpr double kSpectrumMaximumRise = 148;

struct Configuration {
    uint32_t count = 7200;
    float radius = 1;
    float speed = 1;
    uint32_t musicReactive = 1;
    uint32_t choreography = 1;
    float choreographySpeed = 1;
    uint32_t beatSync = 1;
    uint32_t randomChoreography = 1;
    uint32_t choreographySeed = 0x71A39F5u;
    uint32_t captureInterpolation = 0;
    uint32_t disableParked = 1;
    uint32_t partitionPhysics = 1;
    uint32_t partitionBodies = 450;
    uint32_t cachedBodies = 1;
    uint32_t cachedPublication = 1;
    uint32_t spectrumColumns = 63;
};

struct Drive {
    std::array<float, 63> bands{};
    std::array<float, 63> rawBands{};
    float energy = 0, strength = 0;
    uint64_t beat = 0;
    uint32_t sampleRate = 48000;
    uint32_t rawValid = 0;
};

struct Particle {
    float x = 0, y = 0, radius = 0, opacity = 0;
    float landingAge = -1;
    float frequencyHz = 0, spectrum = 0;
    float accent = 0;
    int16_t deltaX256 = 0, deltaY256 = 0;
};

struct FrameHeader {
    std::array<float, kMaximumNozzles> columnLevels{}, columnPeaks{};
    uint32_t columnCount = 63;
    uint32_t count = 0, visible = 0;
    uint32_t width = 320;
    uint64_t steps = 0, physicsNs = 0, maximumPhysicsNs = 0, recycled = 0;
    uint64_t beats = 0;
    float energy = 0, pulse = 0;
    float accentMean = 0;
    uint32_t accented = 0;
    uint64_t onsets = 0;
    uint64_t choreographyChanges = 0;
    uint32_t choreographyPattern = 0;
    float lightPhase = 0;
    float interpolation = 0, motionSpeed = 1;
    uint64_t sampleMonotonicNs = 0;
    bool active = false;
};

struct Frame : FrameHeader {
    std::vector<Particle> particles;
};

// Borrowed bytes: the caller must retain the matching background read lease.
struct FrameView : FrameHeader {
    std::span<const Particle> particles;
};

uint32_t frameSnapshotBytes(uint32_t count);
bool readFrameView(std::span<const std::byte> bytes, uint32_t maximumCount, FrameView& frame);
bool readFrameSnapshot(std::span<const std::byte> bytes, uint32_t maximumCount, Frame& frame);

Kind kindForId(std::string_view id);
uint32_t spectrumColumnsForId(std::string_view id);
const char* pluginId(Kind kind);
const char* folder(Kind kind);
const char* name(Kind kind);
uint32_t baseParticleCount(Kind kind);
uint32_t maximumBaseParticles(Kind kind);
uint32_t defaultParticleCount(Kind kind);
float defaultParticleRadius(Kind kind);
uint32_t maximumParticles(Kind kind);
bool validConfiguration(const Configuration& configuration);

class Model final {
public:
    explicit Model(Kind kind);
    Model(Kind kind, Configuration configuration, bool measure = false);
    ~Model();
    void configure(Configuration configuration);
    void drive(const Drive& drive);
    void advance(double seconds);
    void suspend();
    const Frame& frame() const;
    uint64_t publicationNanoseconds() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::shared_ptr<cdsdk::BackgroundModel> makeWorker(Kind kind);
std::shared_ptr<cdsdk::BackgroundModel> makeWorker(Kind kind, Configuration configuration);
}  // namespace fountains
