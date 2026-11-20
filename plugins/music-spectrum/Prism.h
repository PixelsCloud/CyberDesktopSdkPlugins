#pragma once

#include <string>

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct RhythmFrame;
struct View;

struct PrismCaption {
    std::wstring artist, title, elapsed;
};

void drawPrism(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style,
               const PrismCaption* caption, const RhythmFrame* rhythm);
}  // namespace musicspectrum
