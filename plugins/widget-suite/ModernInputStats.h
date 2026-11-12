#pragma once

#include <CyberCanvas/Types.h>

#include <array>

struct CdInputStats;

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
struct WidgetAppearance;
}  // namespace cdsdk

namespace widgetplugin {
struct InputStatsColumn {
    cybercanvas::Rect icon, title, today, count, total;
};

struct InputStatsLayout {
    cybercanvas::Rect bounds, divider;
    std::array<InputStatsColumn, 2> columns;
    double unit = 1;
};

InputStatsLayout arrangeInputStats(double width, double height);
void drawInputStats(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
                    const cdsdk::WidgetAppearance& appearance, const cdsdk::Settings& settings,
                    const CdInputStats& stats, const InputStatsLayout& layout);
}  // namespace widgetplugin
