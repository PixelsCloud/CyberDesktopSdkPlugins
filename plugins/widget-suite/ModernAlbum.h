#pragma once

#include <CyberCanvas/Types.h>

#include <array>
#include <memory>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
struct WidgetAppearance;
}  // namespace cdsdk

namespace widgetplugin {
struct Photo;
struct AlbumPlayback;

struct ModernAlbumLayout {
    cybercanvas::Rect frame, photo, toolbar, counter, caption;
    std::array<cybercanvas::Rect, 3> buttons;
    double radius = 10;
};

ModernAlbumLayout arrangeModernAlbum(double width, double height, double radius = 10);
bool modernAlbumPhotoHit(const ModernAlbumLayout& layout, double x, double y, bool counter);

class ModernAlbumView final {
public:
    ModernAlbumView();
    ~ModernAlbumView();
    void draw(cdsdk::Canvas& canvas, cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
              const cdsdk::WidgetAppearance& appearance, const cdsdk::Settings& settings,
              const ModernAlbumLayout& layout, const Photo& photo, const Photo& previous, float fade,
              AlbumPlayback playback, bool hovered);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace widgetplugin
