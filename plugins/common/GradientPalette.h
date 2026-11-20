#pragma once

#include <cstdint>

namespace musicpalette {
// The returned hue is in turns around the colour wheel.
class HueDrift {
public:
    HueDrift();
    float offset(double seconds) const;

private:
    std::uint32_t seed_;
};

std::uint32_t wheelColor(double turns);
}  // namespace musicpalette
