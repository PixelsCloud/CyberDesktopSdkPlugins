#pragma once

namespace cybercanvas {
class Canvas;
}

namespace cdsdk {
class Icons;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace airplugin {
struct Snapshot;
struct Spec;

void drawModernAir(cybercanvas::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Icons& icons, Spec spec,
                   const cdsdk::Settings& settings, const Snapshot& data, bool loading, double width, double height);
}  // namespace airplugin
