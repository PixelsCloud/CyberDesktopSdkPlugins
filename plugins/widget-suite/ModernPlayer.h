#pragma once

#include <memory>
#include <string>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
struct WidgetAppearance;
}  // namespace cdsdk

namespace widgetplugin {
struct Spec;
struct PlayerLayout;
struct Media;

struct PlayerCaption {
    std::wstring title, suffix, detail;
};

PlayerCaption modernPlayerCaption(const Media&);
PlayerLayout arrangeModernPlayer(Spec, double width, double height);

class ModernPlayer {
public:
    ModernPlayer();
    ~ModernPlayer();
    void draw(cdsdk::Canvas&, const cdsdk::WindowsFonts&, cdsdk::Controls&, Spec, const cdsdk::Settings&,
              const cdsdk::WidgetAppearance&, const Media&, double width, double height, int pressed);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace widgetplugin
