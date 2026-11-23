#pragma once

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct RhythmFrame;
struct View;
void drawLightTunnel(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm,
                     const cdsdk::WidgetAppearance& style, int layoutRows);
}  // namespace musicspectrum
