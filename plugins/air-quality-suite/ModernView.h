#pragma once

#include <filesystem>

namespace cybercanvas {
class Canvas;
}

namespace cdsdk {
class Images;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace airplugin {
struct Snapshot;
struct Spec;

void drawModernAir(cybercanvas::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Images& images,
                   const std::filesystem::path& assets, Spec spec, const cdsdk::Settings& settings,
                   const Snapshot& data, bool loading, double width, double height);
}  // namespace airplugin
