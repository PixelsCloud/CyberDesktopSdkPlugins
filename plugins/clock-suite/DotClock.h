#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace cybercanvas {
class Canvas;
struct Rect;
}  // namespace cybercanvas

namespace clockplugin {
struct Options;
struct Time;

struct DotParticle {
    double x = 0, y = 0, opacity = 1;
};

class DotClock {
public:
    DotClock();
    ~DotClock();
    bool update(Time time, const Options& options, uint64_t now, bool enabled);
    void reset();
    std::span<const DotParticle> particles() const;
    double secondsOffset(size_t digit) const;
    void draw(cybercanvas::Canvas& canvas, std::wstring_view text, cybercanvas::Rect box, const Options& options,
              bool round, bool wide, bool secondsOnly = false);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace clockplugin
