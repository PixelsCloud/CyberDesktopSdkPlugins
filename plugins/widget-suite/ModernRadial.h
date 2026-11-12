#pragma once

#include <memory>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
struct WidgetAppearance;
}  // namespace cdsdk

namespace widgetplugin {
struct Media;
struct Spectrum;

class ModernRadial {
public:
    ModernRadial();
    ~ModernRadial();
    void draw(cdsdk::Canvas&, cdsdk::WindowsFonts&, cdsdk::Controls&, const cdsdk::Settings&,
              const cdsdk::WidgetAppearance&, const Spectrum&, const Media&, double width, double height);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace widgetplugin
