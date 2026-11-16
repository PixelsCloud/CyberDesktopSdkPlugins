#pragma once

#include <CyberCanvas/Types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace luminousfibers {
inline constexpr size_t kBands = 63;
inline constexpr size_t kFibers = 252;
inline constexpr size_t kCurveSections = 8;

struct Fiber {
    std::array<cybercanvas::Point, 1 + 3 * kCurveSections> curve{};
    cybercanvas::Point tip{};
    uint32_t band = 0, tint = 0;
    uint64_t generation = 0;
    double growth = 0;
    float visibility = 1;
    float depth = 0, energy = 0, light = 0, width = 0, tipScale = 0;
};

struct Frame {
    std::array<Fiber, kFibers> fibers{};
    uint64_t revision = 0;
};

class Model final {
public:
    Model();
    ~Model();
    void feed(std::span<const float> samples);
    void resetInput();
    bool advance(double seconds, bool stale, double gain = 1.6, double releaseMs = 190);
    bool active() const;
    const Frame& frame() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace luminousfibers
