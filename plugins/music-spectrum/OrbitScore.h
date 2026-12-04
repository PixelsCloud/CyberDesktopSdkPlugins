#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace cdsdk {
class Canvas;
}

namespace musicspectrum {
class OrbitScore final {
public:
    bool advance(std::span<const float> bands, double seconds, double gain);
    void draw(cdsdk::Canvas& canvas, double width, double height, uint32_t foreground) const;

private:
    struct Note {
        double birth;
        float lane;
        float strength;
    };

    std::array<Note, 192> notes_{};
    std::array<float, 63> envelope_{};
    std::array<double, 6> lastAttack_{};
    double clock_ = 0;
    size_t head_ = 0, count_ = 0;
};
}  // namespace musicspectrum
