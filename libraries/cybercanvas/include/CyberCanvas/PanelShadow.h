#pragma once

#include <memory>

#include "CyberCanvas/Types.h"

struct ID2D1RenderTarget;

namespace cybercanvas {
// Cached native gradients form a soft rounded panel shadow without allocating
// a panel-sized texture. One geometry/style is retained per painter.
class PanelShadow {
public:
    PanelShadow();
    ~PanelShadow();
    PanelShadow(const PanelShadow&) = delete;
    PanelShadow& operator=(const PanelShadow&) = delete;

    // Returns true only when target-bound brushes were rebuilt. Coordinates and
    // the fixed 5px feather / 1px downward offset are logical drawing units.
    bool draw(ID2D1RenderTarget& target, Rect area, double radius, uint32_t rgba);
    void reset() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cybercanvas
