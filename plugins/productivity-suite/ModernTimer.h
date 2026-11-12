#pragma once

#include <CyberCanvas/Types.h>

#include <memory>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace productivity {
struct Data;

struct ModernTimerLayout {
    cybercanvas::Rect titleIcon, title, dial, time, caption, start, reset;
    double scale = 1;
};

ModernTimerLayout modernTimerLayout(double width, double height);

class ModernTimer final {
public:
    ModernTimer();
    ~ModernTimer();
    void paint(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
               const cdsdk::Settings& settings, const Data& data, double width, double height);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace productivity
