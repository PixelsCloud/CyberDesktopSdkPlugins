#include "plugins/music-spectrum/View.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include "plugins/common/CircularSpectrum.h"
#include "plugins/widget-suite/Widget.h"

namespace musicspectrum {
bool isRhythm(Kind kind) {
    return kind == Kind::Drum || kind == Kind::Flaps || kind == Kind::Pads || kind == Kind::Trail ||
           kind == Kind::Topography || kind == Kind::Prism || kind == Kind::StageLights || kind == Kind::NeonEars ||
           kind == Kind::LightTunnel || kind == Kind::CarnivalOrb || kind == Kind::EchoPortal;
}

bool usesThirdColor(Kind kind) {
    return kind == Kind::RoseCubes || kind == Kind::LightTunnel || kind == Kind::NeonEars ||
           kind == Kind::PhotonString || kind == Kind::DotWave || kind == Kind::StageLights || kind == Kind::Mirror ||
           kind == Kind::Prism || kind == Kind::Segmented || kind == Kind::Drum || kind == Kind::Pads ||
           kind == Kind::Trail;
}

size_t bandCount(Kind kind) {
    switch (kind) {
        case Kind::Bilateral:
            return 32;
        case Kind::Segmented:
            return 12;
        case Kind::Crystal:
            return 32;
        case Kind::Square:
        case Kind::Zigzag:
        case Kind::AzureRing:
            return 48;
        case Kind::EchoPortal:
        case Kind::CarnivalOrb:
        case Kind::OrbitScore:
        case Kind::RoseCubes:
        case Kind::PhotonString:
        case Kind::NeonEars:
        case Kind::DotWave:
        case Kind::LightTunnel:
        case Kind::StageLights:
        case Kind::Mirror:
        case Kind::Topography:
            return 63;
        case Kind::Spiral:
        case Kind::Heart:
            return 128;
        case Kind::Prism:
            return kPrismSpectrumBars;
        case Kind::Drum:
        case Kind::Flaps:
        case Kind::Pads:
        case Kind::Trail:
            return 0;
    }
    return 0;
}

double logicalWidth(Kind kind) {
    return kind == Kind::Segmented || kind == Kind::Square || kind == Kind::Spiral || kind == Kind::Drum ||
                   kind == Kind::Pads || kind == Kind::Heart
               ? 160
               : 320;
}

const char* pluginId(Kind kind) {
    switch (kind) {
        case Kind::Mirror:
            return "com.cyberdesktop.music.mirror-spectrum.4x2";
        case Kind::StageLights:
            return "com.cyberdesktop.music.stage-lights.4x2";
        case Kind::LightTunnel:
            return "com.cyberdesktop.music.light-tunnel.4x2";
        case Kind::EchoPortal:
            return "com.cyberdesktop.music.echo-portal.4x2";
        case Kind::CarnivalOrb:
            return "com.cyberdesktop.music.carnival-orb.4x2";
        case Kind::OrbitScore:
            return "com.cyberdesktop.music.orbit-score.4x2";
        case Kind::RoseCubes:
            return "com.cyberdesktop.music.rose-cubes.4x2";
        case Kind::PhotonString:
            return "com.cyberdesktop.music.photon-string.4x2";
        case Kind::NeonEars:
            return "com.cyberdesktop.music.neon-ears.4x2";
        case Kind::DotWave:
            return "com.cyberdesktop.music.dot-wave.4x2";
        case Kind::Bilateral:
            return "com.cyberdesktop.music.bilateral-spectrum.4x2";
        case Kind::Segmented:
            return "com.cyberdesktop.music.segmented-spectrum.2x2";
        case Kind::Crystal:
            return "com.cyberdesktop.music.crystal-spectrum.4x2";
        case Kind::Square:
            return "com.cyberdesktop.music.square-spectrum.2x2";
        case Kind::Spiral:
            return "com.cyberdesktop.music.spiral-spectrum.2x2";
        case Kind::Zigzag:
            return "com.cyberdesktop.music.zigzag-spectrum.4x2";
        case Kind::Drum:
            return "com.cyberdesktop.music.rhythm-drum.2x2";
        case Kind::Flaps:
            return "com.cyberdesktop.music.rhythm-flaps.4x2";
        case Kind::Pads:
            return "com.cyberdesktop.music.rhythm-pads.2x2";
        case Kind::Trail:
            return "com.cyberdesktop.music.rhythm-trail.4x2";
        case Kind::Heart:
            return "com.cyberdesktop.music.heart-spectrum.2x2";
        case Kind::AzureRing:
            return "com.cyberdesktop.music.azure-ring.4x2";
        case Kind::Prism:
            return "com.cyberdesktop.music.prism-radar.4x2";
        case Kind::Topography:
            return "com.cyberdesktop.music.topography.4x2";
    }
    return "";
}

const char* packageFolder(Kind kind) {
    switch (kind) {
        case Kind::Mirror:
            return "mirror-4x2";
        case Kind::StageLights:
            return "stage-lights-4x2";
        case Kind::LightTunnel:
            return "light-tunnel-4x2";
        case Kind::EchoPortal:
            return "echo-portal-4x2";
        case Kind::CarnivalOrb:
            return "carnival-orb-4x2";
        case Kind::OrbitScore:
            return "orbit-score-4x2";
        case Kind::RoseCubes:
            return "rose-cubes-4x2";
        case Kind::PhotonString:
            return "photon-string-4x2";
        case Kind::NeonEars:
            return "neon-ears-4x2";
        case Kind::DotWave:
            return "dot-wave-4x2";
        case Kind::Bilateral:
            return "bilateral-4x2";
        case Kind::Segmented:
            return "segmented-2x2";
        case Kind::Crystal:
            return "crystal-4x2";
        case Kind::Square:
            return "square-2x2";
        case Kind::Spiral:
            return "spiral-2x2";
        case Kind::Zigzag:
            return "zigzag-4x2";
        case Kind::Drum:
            return "drum-2x2";
        case Kind::Flaps:
            return "flaps-4x2";
        case Kind::Pads:
            return "pads-2x2";
        case Kind::Trail:
            return "trail-4x2";
        case Kind::Heart:
            return "heart-2x2";
        case Kind::AzureRing:
            return "azure-ring-4x2";
        case Kind::Prism:
            return "prism-radar-4x2";
        case Kind::Topography:
            return "topography-4x2";
    }
    return "";
}

Kind kindForId(const char* id) {
    constexpr std::array kinds{
        Kind::Bilateral,  Kind::Segmented,   Kind::Crystal,   Kind::Square,      Kind::Spiral,      Kind::Zigzag,
        Kind::Drum,       Kind::Flaps,       Kind::Pads,      Kind::Trail,       Kind::Heart,       Kind::AzureRing,
        Kind::Topography, Kind::Prism,       Kind::Mirror,    Kind::StageLights, Kind::DotWave,     Kind::PhotonString,
        Kind::NeonEars,   Kind::LightTunnel, Kind::RoseCubes, Kind::OrbitScore,  Kind::CarnivalOrb, Kind::EchoPortal};
    for (const auto kind : kinds) {
        if (id && std::string_view(id) == pluginId(kind)) {
            return kind;
        }
    }
    return Kind::Bilateral;
}

View spectrumView(Kind kind, const widgetplugin::Spectrum& spectrum) {
    View result;
    result.count = bandCount(kind);
    for (size_t i = 0; i < result.count; ++i) {
        if (result.count > widgetplugin::Spectrum::count) {
            // The dense spiral interpolates adjacent host bands. Positions
            // remain fixed, including the first and last available frequency.
            const double position = double(i) * (widgetplugin::Spectrum::count - 1) / (result.count - 1);
            result.levels[i] = spectrum.sample(position);
            result.peaks[i] = spectrum.sample(position, true);
            continue;
        }
        // Disjoint fixed groups of the host's logarithmic FFT bands. No energy
        // sorting or shared beat envelope: each column/row keeps its frequency.
        const size_t first = i * widgetplugin::Spectrum::count / result.count;
        const size_t last = (i + 1) * widgetplugin::Spectrum::count / result.count - 1;
        result.levels[i] = spectrum.range(double(first), double(last));
        result.peaks[i] = spectrum.range(double(first), double(last), true);
    }
    return result;
}

double spectrumViewSample(const View& view, double phase, bool peaks) {
    if (!view.count) {
        return 0.;
    }
    const double position = std::clamp(phase, 0., 1.) * (view.count - 1);
    const size_t first = size_t(position);
    const auto& values = peaks ? view.peaks : view.levels;
    return std::lerp(double(values[first]), double(values[std::min(first + 1, view.count - 1)]), position - first);
}

double circularViewSample(const View& view, size_t index, size_t bars, bool peaks) {
    return widgetplugin::circularSpectrumBar(index, bars, [&](size_t column, size_t count) {
        return spectrumViewSample(view, count > 1 ? double(column) / (count - 1) : 0., peaks);
    });
}
}  // namespace musicspectrum
