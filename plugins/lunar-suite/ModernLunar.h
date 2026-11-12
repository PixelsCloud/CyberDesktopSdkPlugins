#pragma once

#include <CyberCanvas/Types.h>

#include <memory>

struct CdRect;

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
}  // namespace cdsdk

namespace lunarplugin {
struct Spec;
struct View;

struct ModernLunarLayout {
    cybercanvas::Rect header, previous, next, caption, day, weekday, lunar, special, dates, footer, today;
    double scale = 1;
    double separator = 0;
};

ModernLunarLayout modernLunarLayout(Spec spec, double width, double height);

class ModernLunar final {
public:
    ModernLunar();
    ~ModernLunar();
    void paint(cdsdk::Canvas& canvas, cdsdk::Controls& controls, Spec spec, const cdsdk::Settings& settings, View view,
               double width, double height);
    void syncInput(cdsdk::Controls& controls, Spec spec, const cdsdk::Settings& settings, View view, CdRect safe);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace lunarplugin
