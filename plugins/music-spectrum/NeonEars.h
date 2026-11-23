#pragma once
#include <cstdint>
#include <memory>
#include <string>

struct CdMediaInfo;

namespace cybercanvas {
class ImageData;
}

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct RhythmFrame;
struct View;
class SpectrumMotion;

class NeonEars final {
public:
    NeonEars();
    ~NeonEars();
    bool receiveCover(const CdMediaInfo& media);
    void draw(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm, const cdsdk::WidgetAppearance& style,
              SpectrumMotion& motion);

private:
    struct Material;
    std::unique_ptr<Material> material_;
    std::string source_, title_;
    uint64_t generation_ = 0;
    std::shared_ptr<const cybercanvas::ImageData> cover_;
};
}  // namespace musicspectrum
