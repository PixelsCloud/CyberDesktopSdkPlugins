#pragma once

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
class SpectrumMotion;
void drawPhotonString(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style,
                      SpectrumMotion& motion, int layoutRows);
}  // namespace musicspectrum
