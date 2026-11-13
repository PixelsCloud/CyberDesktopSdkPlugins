#include "plugins/music-particles/AudioBands.h"

#include <algorithm>
#include <cmath>

namespace musicparticles {
double particleFrequency(size_t index) {
    return 20 * std::pow(800., (double(std::min(index, kParticleBands - 1)) + .5) / kParticleBands);
}

double frequencyAttack(float previous, float current) {
    const double rise = double(current) - previous;
    return rise > std::max(.004, .12 * current) ? rise : 0;
}

std::array<float, kParticleBands> AudioBands::sample(std::span<const float> levels, uint32_t sampleRate) {
    std::array<float, kParticleBands> result{};
    // FFT-only host callbacks omit the PCM rate (0). Keep the standard
    // 20Hz..16kHz spectrum map, as the existing AudioMotion consumer does.
    if (sampleRate == 0) {
        sampleRate = 48000;
    }
    if (levels.size() < 2 || sampleRate < 1000) {
        return result;
    }
    if (sampleRate_ != sampleRate || count_ != levels.size()) {
        sampleRate_ = sampleRate;
        count_ = levels.size();
        const double ceiling = std::min(16000., sampleRate * .48);
        for (size_t i = 0; i < kParticleBands; ++i) {
            const double frequency = particleFrequency(i);
            positions_[i] = frequency > ceiling
                                ? -1
                                : std::max(0., std::log(frequency / 20) / std::log(ceiling / 20) * double(count_) - .5);
        }
    }
    for (size_t i = 0; i < kParticleBands; ++i) {
        if (positions_[i] < 0) {
            continue;
        }
        const double position = std::clamp(positions_[i], 0., double(levels.size() - 1));
        const auto first = size_t(position), second = std::min(first + 1, levels.size() - 1);
        const auto finiteLevel = [](float value) {
            return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0;
        };
        result[i] = std::lerp(finiteLevel(levels[first]), finiteLevel(levels[second]), float(position - first));
    }
    return result;
}
}  // namespace musicparticles
