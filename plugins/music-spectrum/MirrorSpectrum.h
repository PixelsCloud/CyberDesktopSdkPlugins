#pragma once

#include <vector>

namespace cybercanvas {
struct ParticleView;
}

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;

class MirrorSpectrum {
public:
    MirrorSpectrum();
    ~MirrorSpectrum();
    void draw(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style, bool cycleColors,
              unsigned columns);

private:
    struct Spark {
        int generation = -1;
        double level = 0;
    };

    std::vector<Spark> sparks_;
    std::vector<cybercanvas::ParticleView> particles_;
    void drawSparks(cdsdk::Canvas& canvas, const View& view, unsigned low, unsigned middle, unsigned high,
                    unsigned columns, double right);
};
}  // namespace musicspectrum
