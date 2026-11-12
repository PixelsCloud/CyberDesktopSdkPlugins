#pragma once
#include <CyberCanvas/Types.h>

#include <memory>

namespace cdsdk {
class Canvas;
class WindowsFonts;
}  // namespace cdsdk

namespace clockplugin {
struct Spec;
struct Options;
struct Time;

struct ModernAnalogLayout {
    cybercanvas::Rect dial, time, date, weekday;
    double scale = 1, separator = 0;
};

ModernAnalogLayout modernAnalogLayout(Spec spec, const Options& options, double width, double height);

class ModernAnalog final {
public:
    ModernAnalog();
    ~ModernAnalog();
    void paint(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, Spec spec, const Options& options, Time time,
               double width, double height);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace clockplugin
