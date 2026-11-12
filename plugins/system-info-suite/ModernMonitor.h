#pragma once

#include <memory>

namespace cdsdk {
class Canvas;
class WindowsFonts;
}  // namespace cdsdk

namespace monitorplugin {
struct Spec;
struct Options;
struct Values;

class ModernMonitor {
public:
    ModernMonitor();
    ~ModernMonitor();
    void draw(cdsdk::Canvas&, const cdsdk::WindowsFonts&, Spec, const Options&, Values, double width, double height);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace monitorplugin
