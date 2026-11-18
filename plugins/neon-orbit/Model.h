#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace neonorbit {
struct Triangle {
    double x = 160, y = 80, size = 1, angle = 0, tilt = 1, opacity = 0;
};

struct State {
    std::array<float, 63> bands{};
    std::array<float, 63> barBands{};
    std::array<Triangle, 64> triangles{};
    double seconds = 0, bass = 0, high = 0, pulse = 0;
    uint64_t beats = 0;
};

class Model final {
public:
    Model();
    ~Model();
    void feed(std::span<const float> bands, uint32_t sampleRate);
    void advance(double seconds, bool stale, double gain, double speed, unsigned triangles = 36);
    void clearInput();
    const State& state() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace neonorbit
