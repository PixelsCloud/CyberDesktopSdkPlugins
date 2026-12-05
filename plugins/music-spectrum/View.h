#pragma once

#include <array>
#include <cstddef>

namespace widgetplugin {
struct Spectrum;
}

namespace musicspectrum {
inline constexpr size_t kPrismSpectrumBars = 128;

enum class Kind {
    Bilateral,
    Segmented,
    Crystal,
    Square,
    Spiral,
    Zigzag,
    Drum,
    Flaps,
    Pads,
    Trail,
    Heart,
    AzureRing,
    Topography,
    Prism,
    Mirror,
    StageLights,
    DotWave,
    PhotonString,
    NeonEars,
    LightTunnel,
    RoseCubes,
    OrbitScore,
    CarnivalOrb,
    EchoPortal
};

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
    double motionSeconds = 0;
    bool cycleStageColors = false;
    bool scalePrismToBeat = false;
};

View spectrumView(Kind kind, const widgetplugin::Spectrum& spectrum);
double spectrumViewSample(const View& view, double phase, bool peaks = false);
double circularViewSample(const View& view, size_t index, size_t bars, bool peaks = false);
}  // namespace musicspectrum
