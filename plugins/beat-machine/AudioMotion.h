#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace beatmachine {
struct FrequencyRange {
    double low, high;
};

inline constexpr std::array<FrequencyRange, 5> kPistonBassRanges{
    {{30, 60}, {60, 95}, {95, 140}, {140, 220}, {25, 280}}};

struct Signal {
    double bass = 0, middle = 0, high = 0, strength = 0;
    uint64_t beat = 0, accent = 0;
    std::array<double, 5> pistonBass{}, pistonStrength{};
    std::array<uint64_t, 5> pistonBeat{};
    bool bassMapped = false;
};

class AudioMotion {
public:
    void feed(std::span<const float> bands, uint32_t sampleRate = 48000);
    bool advance(double delta, bool stale, double gain = 1);
    void clear();
    const Signal& signal() const;
    bool active() const;

private:
    std::array<double, 3> input_{}, envelope_{}, background_{};
    std::array<double, 5> pistonInput_{}, pistonEnvelope_{}, pistonAttack_{};
    std::array<double, 5> lastPistonBeat_{{-1, -1, -1, -1, -1}};
    Signal signal_;
    double time_ = 0, lastBeat_ = -1, lastAccent_ = -2, attack_ = 0;
};

}  // namespace beatmachine
