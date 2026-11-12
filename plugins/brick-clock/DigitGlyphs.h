#pragma once

#include <CyberCanvas/Types.h>

#include <vector>

namespace brickclock {
using cybercanvas::Point;
using Contours = std::vector<std::vector<Point>>;

enum class DigitFace { Legacy, Flat };

const Contours& glyph(int digit, DigitFace face = DigitFace::Legacy);
bool inGlyph(int digit, Point point, DigitFace face = DigitFace::Legacy);
}  // namespace brickclock
