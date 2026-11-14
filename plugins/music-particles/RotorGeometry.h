#pragma once

#include <CyberCanvas/Types.h>

#include <array>

namespace musicparticles {
// Cubic paper-blade boundaries from hub to tip, in meters (100 logical px/m).
inline constexpr std::array<cybercanvas::Point, 4> kRotorLeading{{{0, 0}, {.08, -.06}, {.06, -.16}, {.03, -.22}}};
inline constexpr std::array<cybercanvas::Point, 4> kRotorTrailing{{{0, 0}, {.17, .05}, {.29, -.08}, {.03, -.22}}};
inline constexpr double kRotorHubRadius = .055;
using RotorBladeMesh = std::array<std::array<cybercanvas::Point, 3>, 8>;
const RotorBladeMesh& rotorBladeMesh();
}  // namespace musicparticles
