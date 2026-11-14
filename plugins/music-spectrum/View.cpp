#include "plugins/music-spectrum/View.h"

#include <array>
#include <string_view>

#include "plugins/widget-suite/Widget.h"

namespace musicspectrum {
bool isRhythm(Kind kind) {
    return kind == Kind::Drum || kind == Kind::Flaps || kind == Kind::Pads || kind == Kind::Trail;
}

bool usesThirdColor(Kind kind) {
    return kind == Kind::Segmented || kind == Kind::Drum || kind == Kind::Pads || kind == Kind::Trail;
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
            return 48;
        case Kind::Spiral:
        case Kind::Heart:
            return 128;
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
    }
    return "";
}

const char* packageFolder(Kind kind) {
    switch (kind) {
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
    }
    return "";
}

Kind kindForId(const char* id) {
    constexpr std::array kinds{Kind::Bilateral, Kind::Segmented, Kind::Crystal, Kind::Square,
                               Kind::Spiral,    Kind::Zigzag,    Kind::Drum,    Kind::Flaps,
                               Kind::Pads,      Kind::Trail,     Kind::Heart};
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
}  // namespace musicspectrum
