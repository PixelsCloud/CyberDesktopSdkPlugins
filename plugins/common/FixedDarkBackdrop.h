#pragma once

#include <array>
#include <string_view>

namespace cdsdk {

inline constexpr std::array<std::string_view, 14> kFixedDarkBackdropPlugins{
    "com.cyberdesktop.music.azure-ring.4x2",   "com.cyberdesktop.music.carnival-orb.4x2",
    "com.cyberdesktop.music.dot-wave.4x2",     "com.cyberdesktop.music.echo-portal.4x2",
    "com.cyberdesktop.music.light-tunnel.4x2", "com.cyberdesktop.music.mirror-spectrum.4x2",
    "com.cyberdesktop.music.neon-ears.4x2",    "com.cyberdesktop.music.neon-orbit.4x2",
    "com.cyberdesktop.music.orbit-score.4x2",  "com.cyberdesktop.music.photon-string.4x2",
    "com.cyberdesktop.music.prism-radar.4x2",  "com.cyberdesktop.music.rose-cubes.4x2",
    "com.cyberdesktop.music.stage-lights.4x2", "com.cyberdesktop.music.topography.4x2",
};

}  // namespace cdsdk
