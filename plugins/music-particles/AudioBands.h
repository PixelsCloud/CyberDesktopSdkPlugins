#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace musicparticles {
inline constexpr size_t kParticleBands = 64;
double particleFrequency(size_t index);
double frequencyAttack(float previous, float current);

class AudioBands final {
public:
    std::array<float, kParticleBands> sample(std::span<const float> levels, uint32_t sampleRate);

private:
    std::array<double, kParticleBands> positions_{};
    uint32_t sampleRate_ = 0;
    size_t count_ = 0;
};
}  // namespace musicparticles
