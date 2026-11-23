#pragma once

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
struct RhythmFrame;
void drawCarnivalOrb(cdsdk::Canvas& c, const View& view, const RhythmFrame* rhythm,
                     const cdsdk::WidgetAppearance& style);
}  // namespace musicspectrum
