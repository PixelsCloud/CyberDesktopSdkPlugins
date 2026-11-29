#pragma once

#include <CyberCanvas/Types.h>

#include <memory>
#include <string_view>

struct CdCreateContext;

namespace cdsdk {
class Canvas;
class WindowsFonts;
}  // namespace cdsdk

namespace clockplugin {
struct Options;
struct Rect;
struct Spec;
struct Time;

struct LcdClockLayout {
    cybercanvas::Rect time, month, day, weekday, second, secondLabel, format, caption, calendarIcon;
    double unit = 1, leftDivider = 0, rightDivider = 0;
    bool wide = false, footer = false;
};

struct LcdClockText {
    std::wstring_view time, caption, weekday;
};

LcdClockLayout arrangeLcdClock(Spec spec, const Options& options, double width, double height);

class LcdClock final {
public:
    LcdClock();
    ~LcdClock();
    void bind(const CdCreateContext& context);
    double text(cdsdk::Canvas& canvas, std::wstring_view value, Rect box, const Options& options,
                bool alignStart = false);
    void paint(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, Spec spec, const Options& options, Time time,
               LcdClockText text, double width, double height);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace clockplugin
