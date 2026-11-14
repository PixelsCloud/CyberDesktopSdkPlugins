#pragma once

#include <array>
#include <cstddef>

namespace widgetplugin {
struct Spectrum;
}

namespace musicspectrum {
enum class Kind { Bilateral, Segmented, Crystal, Square, Spiral, Zigzag, Drum, Flaps, Pads, Trail, Heart };

bool isRhythm(Kind kind);
bool usesThirdColor(Kind kind);

size_t bandCount(Kind kind);
double logicalWidth(Kind kind);

const char* pluginId(Kind kind);
const char* packageFolder(Kind kind);
Kind kindForId(const char* id);

struct View {
    std::array<float, 128> levels{}, peaks{};
    size_t count = 0;
};

View spectrumView(Kind kind, const widgetplugin::Spectrum& spectrum);
}  // namespace musicspectrum
