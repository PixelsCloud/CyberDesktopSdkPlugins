#pragma once

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
struct RhythmFrame;
void drawEchoPortal(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm,
                    const cdsdk::WidgetAppearance& style);
}  // namespace musicspectrum
