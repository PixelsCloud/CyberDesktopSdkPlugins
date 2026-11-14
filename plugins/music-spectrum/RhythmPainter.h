#pragma once

#include <memory>

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
enum class Kind;
struct RhythmFrame;

class RhythmPainter final {
public:
    RhythmPainter();
    ~RhythmPainter();
    void draw(cdsdk::Canvas& canvas, Kind kind, const RhythmFrame& frame, const cdsdk::WidgetAppearance& style,
              double unit, double ox, double oy, bool compact = false, double plotWidth = 0);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicspectrum
