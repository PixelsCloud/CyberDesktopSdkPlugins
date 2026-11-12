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

struct DiskReading {
    double fraction = 0;
    bool valid = false, warning = false;
};

struct ModernDiskLayout {
    cybercanvas::Rect bounds, icon, drive, total, status, usedLabel, usage, freeLabel, freeValue, track, freePanel,
        statusIcon;
    double scale = 1;
    bool large = false;
};

DiskReading diskReading(const Data& data);
ModernDiskLayout modernDiskLayout(bool large, double width, double height);
void paintModernDisk(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                     const cdsdk::Settings& settings, const Data& data, const ModernDiskLayout& layout);
}  // namespace productivity
