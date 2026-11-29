#pragma once

#include <algorithm>
#include <limits>
#include <vector>

#include "plugins/mechanical-pixels/Pixels.h"

namespace pixeldesk {
// Draw 5x7 digits, punctuation and IEC unit labels as a single aligned run.
void pixelDigits(cybercanvas::Canvas& canvas, std::string_view text, cybercanvas::Rect area, uint32_t color,
                 bool separated = false, cybercanvas::TextAlign align = cybercanvas::TextAlign::Center);
}  // namespace pixeldesk
