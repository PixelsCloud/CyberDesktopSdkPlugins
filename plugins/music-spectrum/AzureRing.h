#pragma once

#include <cstdint>
#include <optional>

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
void drawAzureRing(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style,
                   std::optional<uint32_t> gradientEnd, std::optional<float> hueOffset);
}  // namespace musicspectrum
