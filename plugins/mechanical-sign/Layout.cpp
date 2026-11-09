#include <algorithm>

#include "plugins/mechanical-sign/Sign.h"

namespace mechanicalsign {
cybercanvas::Rect Geometry::slot(size_t index) const {
    return casing.local({241 + index * 148., 236, 130, 230});
}

double Geometry::mechanismY() const {
    return 519;
}

double Geometry::mechanismScale() const {
    return .65;
}

Geometry geometry(Format format, double aspect) {
    // The immutable plugin identity and legacy format values stay readable.
    // Only the approved 4x1 device is offered; photographic geometry stays rigid.
    (void)format;
    Geometry result{2172, 724, true};
    if (aspect > 0) {
        result.casing.verticalBand = {275, 315};
        result.casing.verticalBand2 = {387, 427};
        result.casing.expansion.height = std::max(0., 2107 / aspect - 459);
        result.casing.rigidColumn = 224;
        result.casing.visible = {31, 138, 2107, 459};
        result.height += result.casing.expansion.height;
    }
    return result;
}

Format formatFor(const CdLayout& layout) {
    (void)layout;
    return Format::Compact;
}
}  // namespace mechanicalsign
