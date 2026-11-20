#include "plugins/common/GradientPalette.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace musicpalette {
namespace {
double sample(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return double(x) / 4294967296.;
}
}  // namespace

HueDrift::HueDrift() : seed_(std::random_device{}()) {}

float HueDrift::offset(double seconds) const {
    const double position = std::max(0., seconds) / (16 + 6 * sample(seed_));
    const double whole = std::floor(position);
    const auto key = seed_ + static_cast<std::uint32_t>(std::fmod(whole, 4294967296.));
    const double t = position - whole;
    const double wander = std::lerp(sample(key), sample(key + 1), t * t * (3 - 2 * t));
    const double turns = sample(seed_ ^ 0x9e3779b9u) + seconds / 90 + .42 * wander;
    return static_cast<float>(turns - std::floor(turns));
}

std::uint32_t wheelColor(double turns) {
    const auto channel = [turns](double shift) {
        const double x = turns + shift;
        const double ramp = std::clamp(std::abs((x - std::floor(x)) * 6 - 3) - 1, 0., 1.);
        return static_cast<std::uint32_t>(std::lround(255 * (.30 + .70 * ramp)));
    };
    return (channel(0) << 24) | (channel(2. / 3) << 16) | (channel(1. / 3) << 8) | 255u;
}
}  // namespace musicpalette
