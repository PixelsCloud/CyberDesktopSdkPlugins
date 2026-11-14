#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace musicspectrum {
enum class Kind;

struct RhythmMark {
    float age = 0, strength = 0;
    unsigned channel = 0;
};

struct RhythmFrame {
    std::array<float, 3> pulse{}, strength{};
    std::array<float, 3> age{{10, 10, 10}};
    std::array<uint64_t, 3> hits{};
    std::array<RhythmMark, 128> marks{};
    size_t count = 0;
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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicspectrum
