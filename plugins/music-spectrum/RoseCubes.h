#pragma once

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
void drawRoseCubes(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style, double width,
                   double height, int layoutRows);
}  // namespace musicspectrum
