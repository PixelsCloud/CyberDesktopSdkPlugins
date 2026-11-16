#include "plugins/particle-fountains/AudioResponse.h"

#include <algorithm>
#include <cmath>

namespace fountains {
float spectrumResponse(float raw, double gain) {
    if (!std::isfinite(raw) || !std::isfinite(gain) || raw < .002f || gain <= 0) {
        return 0;
    }
    return float(std::pow(std::clamp((raw - .0015) * gain * 7.5, 0., 1.), .48));
}
}  // namespace fountains
