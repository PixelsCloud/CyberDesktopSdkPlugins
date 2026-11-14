#include "plugins/music-particles/RotorGeometry.h"

#include <cstddef>

namespace musicparticles {
namespace {
cybercanvas::Point cubic(const std::array<cybercanvas::Point, 4>& curve, double t) {
    const double s = 1 - t;
    return {s * s * s * curve[0].x + 3 * s * s * t * curve[1].x + 3 * s * t * t * curve[2].x + t * t * t * curve[3].x,
            s * s * s * curve[0].y + 3 * s * s * t * curve[1].y + 3 * s * t * t * curve[2].y + t * t * t * curve[3].y};
}
}  // namespace

const RotorBladeMesh& rotorBladeMesh() {
    // Five strips follow the shared curved silhouette within a pixel. Split
    // them into strictly convex triangles once, outside the simulation loop.
    static const auto mesh = [] {
        RotorBladeMesh result{};
        cybercanvas::Point left{}, right{};
        size_t next = 0;
        for (size_t slice = 1; slice <= 5; ++slice) {
            const double t = double(slice) / 5;
            const auto a = cubic(kRotorLeading, t), b = cubic(kRotorTrailing, t);
            if (slice == 1) {
                result[next++] = {left, a, b};
            } else if (slice == 5) {
                result[next++] = {left, a, right};
            } else {
                result[next++] = {left, a, b};
                result[next++] = {left, b, right};
            }
            left = a;
            right = b;
        }
        return result;
    }();
    return mesh;
}
}  // namespace musicparticles
