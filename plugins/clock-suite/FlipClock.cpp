#include "plugins/clock-suite/FlipClock.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace clockplugin {
namespace {
std::array<int, 3> digits(Time time, const Options& options) {
    return {options.twelveHour ? (time.hour % 12 ? time.hour % 12 : 12) : time.hour, time.minute, time.second};
}
}  // namespace

void FlipTimeline::reset(Time time, const Options& options, uint64_t now) {
    minuteBeforeSecond = time.second;
    const auto current = digits(time, options);
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = {current[i], current[i], now};
}

FlipPose FlipTimeline::sample(Time time, const Options& options, uint64_t now) {
    const auto current = digits(time, options);
    const bool rollover = values[1].after >= 0 && values[1].after != current[1];
    if (rollover) {
        // Retain the departing footer while the full minute leaf is moving.
        minuteBeforeSecond = values[2].after;
    }
    FlipPose pose;
    pose.minuteBeforeSecond = minuteBeforeSecond;
    for (size_t i = 0; i < values.size(); ++i) {
        auto& value = values[i];
        if (i == 2 && !options.seconds)
            value = {current[i], current[i], now};
        if (value.after < 0)
            value = {current[i], current[i], now};
        else if (value.after != current[i]) {
            const uint64_t delay = i == 0 && rollover ? uint64_t(std::min(65., options.flipDurationMs * .1)) : 0;
            value = {value.after, current[i], now + delay};
        }
        const double duration = i == 2 ? flipSecondsDuration(options.flipDurationMs) : options.flipDurationMs;
        const double progress =
            value.before == value.after
                ? 1
                : std::clamp(double(now >= value.started ? now - value.started : 0) / duration, 0.0, 1.0);
        pose.values[i] = {value.before, value.after, progress};
        if (progress >= 1)
            value.before = value.after;
    }
    return pose;
}

bool FlipTimeline::active(uint64_t now, double duration) const {
    for (size_t i = 0; i < values.size(); ++i) {
        const auto& value = values[i];
        const double limit = i == 2 ? flipSecondsDuration(duration) : duration;
        if (value.before != value.after && value.after >= 0 && (now < value.started || now - value.started < limit))
            return true;
    }
    return false;
}

FlipGeometry arrangeFlip(Spec spec, double width, double height, bool showSeconds) {
    FlipGeometry result;
    if (width <= 0 || height <= 0)
        return result;
    // The host already supplies the six-pixel safe area. All card faces and
    // their receding perspective motion stay inside these bounds.
    const double w = width, h = height;
    const double gap = std::min(8.0, std::min(w, h) * .1);
    if (spec.columns == 4) {
        const double cardWidth = std::max(1.0, (w - gap) * .5);
        result.hours = {0, 0, cardWidth, h};
        result.minutes = {cardWidth + gap, 0, cardWidth, h};
    } else {
        const double cardHeight = std::max(1.0, (h - gap) * .5);
        result.hours = {0, 0, w, cardHeight};
        result.minutes = {0, cardHeight + gap, w, cardHeight};
    }
    const auto face = arrangeFlipFace(std::max(1., result.hours.width - 2), std::max(1., result.hours.height - 5));
    result.hourDigits =
        result.minuteDigits = {face.digits.x + 1, face.digits.y + 1, face.digits.width, face.digits.height};
    result.period = {face.period.x + 1, face.period.y + 1, face.period.width, face.period.height};
    if (showSeconds) {
        result.seconds = {result.minutes.x + 1 + face.seconds.x, result.minutes.y + 1 + face.seconds.y,
                          face.seconds.width, face.seconds.height};
    }
    return result;
}

FlipFaceGeometry arrangeFlipFace(double width, double height, bool singleDigit) {
    FlipFaceGeometry result;
    const double inset = height >= 120 ? 7 : 3;
    const double small = height >= 120 ? 13 : 10;
    const double side = singleDigit ? 6 : 9;
    const double lane = inset + small + 2;
    result.digits = {width * .04, lane, width * .92, std::max(1., height - lane * 2)};
    result.period = {side, inset, std::max(1., std::min(width - side * 2, small * 3)), small};
    result.seconds = {width - side - small * 1.45, height - inset - small, small * 1.45, small};
    result.unit = {std::max(side, width - 53), inset, std::min(43., width * .35), small};
    return result;
}

FlipMotion flipMotion(double progress) {
    const double p = std::clamp(progress, 0., 1.);
    if (p < .43) {
        const double t = p / .43;
        return {false, std::numbers::pi * .5 * t * t};
    }
    const double t = (p - .43) / .57;
    const double angle = t < .84 ? 90 * std::pow(1 - t / .84, 2.2) : 2.2 * std::sin((t - .84) / .16 * std::numbers::pi);
    return {true, std::max(0., angle) * std::numbers::pi / 180};
}

double flipSecondsDuration(double duration) {
    return std::clamp(duration * .35, 140., 220.);
}

FlipMotion flipSecondsMotion(double progress) {
    const double p = std::clamp(progress, 0., 1.);
    const bool lower = p >= .5;
    const double t = lower ? 2 * (1 - p) : 2 * p;
    return {lower, std::numbers::pi * .5 * t * t};
}

}  // namespace clockplugin
