#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "plugins/clock-suite/Clock.h"

namespace cybercanvas {
class Canvas;
}

namespace clockplugin {
struct FlipValue {
    int before = 0, after = 0;
    double progress = 1;
};

struct FlipPose {
    std::array<FlipValue, 3> values;
    int minuteBeforeSecond = -1;
};

class FlipTimeline {
    struct Value {
        int before = -1, after = -1;
        uint64_t started = 0;
    };

    std::array<Value, 3> values;
    int minuteBeforeSecond = -1;

public:
    void reset(Time, const Options&, uint64_t);
    FlipPose sample(Time, const Options&, uint64_t);
    bool active(uint64_t, double duration) const;
};

struct FlipGeometry {
    Rect hours, minutes, seconds;
    Rect hourDigits, minuteDigits, period;
};

FlipGeometry arrangeFlip(Spec, double width, double height, bool seconds);

struct FlipFaceGeometry {
    Rect digits, period, seconds, unit;
};

struct FlipMotion {
    bool lower = false;
    double angle = 0;
};

FlipFaceGeometry arrangeFlipFace(double width, double height, bool singleDigit = false);
FlipMotion flipMotion(double progress);
FlipMotion flipSecondsMotion(double progress);
double flipSecondsDuration(double duration);

struct FlipCacheUsage {
    size_t faceCount = 0, faceBytes = 0, projectionBytes = 0;
    uint64_t projectionAllocations = 0;
};

class FlipRenderer {
public:
    FlipRenderer();
    ~FlipRenderer();
    void bindOutput(const CdCreateContext& context);
    FlipCacheUsage cacheUsage() const;
    void trimCaches();
    bool render(Spec, const Options&, Time, const FlipPose&, const CdFrame&, Rect safe = {},
                std::string* error = nullptr);
    void paintCards(cybercanvas::Canvas&, const std::array<Rect, 3>&, const Options&, const FlipPose&);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}  // namespace clockplugin
