#pragma once
#include <CyberCanvas/Sprites.h>

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
struct RhythmFrame;

class StageLights {
public:
    void draw(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm, const cdsdk::WidgetAppearance& style,
              int layoutRows);

private:
    cybercanvas::SpriteAtlas masks_;
};
}  // namespace musicspectrum
