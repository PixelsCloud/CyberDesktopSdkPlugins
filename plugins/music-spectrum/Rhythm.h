#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace widgetplugin {
struct Spectrum;
}

namespace musicspectrum {
enum class Kind;
constexpr float kTopographyWaveSeconds = 1.65f;

struct RhythmMark {
    float age = 0, strength = 0;
    unsigned channel = 0;
    uint64_t sequence = 0;
};

struct RhythmFrame {
    std::array<float, 3> pulse{}, strength{};
    std::array<float, 3> age{{10, 10, 10}};
    std::array<uint64_t, 3> hits{};
    std::array<RhythmMark, 128> marks{};
    size_t count = 0;
    double stagePhase = 0;
};

class Rhythm final {
public:
    explicit Rhythm(Kind kind);
    ~Rhythm();
    void feed(std::span<const float> values, uint32_t sampleRate);
    bool advance(double seconds, bool stale, double gain, double releaseMs = 170);
    bool active() const;
    void resetInput();
    const RhythmFrame& frame() const;
    const widgetplugin::Spectrum& spectrum() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicspectrum
