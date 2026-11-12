#pragma once

#include <CyberCanvas/Types.h>

#include <array>
#include <memory>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace productivity {
struct Data;

struct ModernNetworkLayout {
    cybercanvas::Rect bounds, divider;
    std::array<cybercanvas::Rect, 2> icons, titles, readings, charts;
    double scale = 1;
    bool wide = false;
};

ModernNetworkLayout modernNetworkLayout(bool wide, double width, double height);

class ModernNetwork {
public:
    ModernNetwork();
    ~ModernNetwork();
    void paint(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
               const cdsdk::Settings& settings, const Data& data, const ModernNetworkLayout& layout);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace productivity
