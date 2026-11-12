#pragma once

#include <CyberCanvas/Types.h>

#include <cstdint>
#include <string>

namespace cdsdk {
class Canvas;
class Controls;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace productivity {
struct Article;
struct Data;
inline constexpr uint32_t kRssRead = 5;

struct ModernRssLayout {
    cybercanvas::Rect bounds, badge, source, status, title, divider, read, previous, page, next;
    double scale = 1;
};

ModernRssLayout modernRssLayout(double width, double height);
std::wstring rssPublication(const Article& article);
void paintModernRss(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                    const cdsdk::Settings& settings, const Data& data, const ModernRssLayout& layout);
}  // namespace productivity
