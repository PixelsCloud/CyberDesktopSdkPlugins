#pragma once

#include <CyberCanvas/Types.h>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace productivity {
struct Data;

struct ModernCountdownLayout {
    cybercanvas::Rect icon, title, date, readout;
    double scale = 1;
    double separator = 0;
};

ModernCountdownLayout modernCountdownLayout(bool wide, double width, double height);
void paintModernCountdown(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                          const cdsdk::Settings& settings, const Data& data, bool wide, double width, double height);

}  // namespace productivity
