#pragma once

#include <cstdint>
#include <memory>
#include <optional>

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;
struct RhythmFrame;

class Topography final {
public:
    Topography();
    ~Topography();
    void draw(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm, const cdsdk::WidgetAppearance& style,
              unsigned rows, std::optional<uint32_t> gradientEnd, std::optional<float> hueOffset);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicspectrum
