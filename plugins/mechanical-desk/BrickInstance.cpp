#include <algorithm>
#include <cmath>
#include <format>

#include "plugins/mechanical-desk/Brick.h"

namespace mechanicaldesk {

std::array<uint64_t, 4> BrickInstance::physicsCounters() const {
    const auto value = model_.stats();
    return {value.steps, value.advanceNanoseconds, value.awakeBodies, value.maximumAdvanceNanoseconds};
}

BrickInstance::BrickInstance(const CdCreateContext& context)
    : settings{{"palette", CD_SETTING_CHOICE, 0, 0, "clay", 0, 0, {"clay", "sand", "slate"}},
               {"animate", CD_SETTING_TOGGLE, 1},
               {"reduced_motion", CD_SETTING_TOGGLE, 0},
               {"debris_count", CD_SETTING_INTEGER, 12, 0, {}, 8, 20}},
      model_(context) {
    environment_.bind(context);
    redraw_.bind(context);
    renderer_.bind(context);
    renderer_.onChange([this] {
        invalidate();
    });
    updates_.bind(context);
    updates_.onInvalidate([this] {
        redraw_.invalidate();
    });
    updates_.onUpdate([this](cybercanvas::AnimationTick tick) {
        // Advance the previous frame before starting a newly changed digit. The idle poll's
        // longer delta must not skip the initial carving phase of a new second.
        bool changed = !frozen() && model_.advance(tick.delta);
        changed |= synchronize(!frozen());
        schedule();
        return cdsdk::UpdateStep{changed, true};
    });
    synchronize(false);
    schedule();
}

BrickInstance::~BrickInstance() {
    updates_.stop();
    renderer_.onChange({});
}

bool BrickInstance::frozen() const {
    return hidden_ || !settings.at("animate").integer || settings.at("reduced_motion").integer;
}

bool BrickInstance::synchronize(bool animate) {
    const auto environment = environment_.snapshot();
    const auto second = environment.unix_ms / 1000;
    if (lastSecond_ && second != *lastSecond_ && second != *lastSecond_ + 1) {
        model_.settle();
        animate = false;
    }
    lastSecond_ = second;
    const auto time = cdsdk::Environment::localTime(environment);
    const int day = time.tm_year * 366 + time.tm_yday;
    const bool dateChanged = day != lastDate_;
    if (dateChanged) {
        date_ = {std::to_wstring(time.tm_year + 1900), std::format(L"{:02}.{:02}", time.tm_mon + 1, time.tm_mday)};
        lastDate_ = day;
    }
    return model_.setTime(time.tm_hour, time.tm_min, time.tm_sec, animate) || dateChanged;
}

void BrickInstance::schedule() {
    model_.pauseBackground(frozen());
    if (hidden_) {
        updates_.stop();
        return;
    }
    const auto now = environment_.snapshot();
    const auto interval = !model_.backgrounded() && !frozen() && model_.active()
                              ? 33u
                              : std::max(16u, uint32_t(1000 - now.unix_ms % 1000));
    updates_.start(interval, now.monotonic_ms);
}

CdResult BrickInstance::render(const CdFrame& frame) {
    model_.consumeBackground();
    updates_.beginFrame();
    redraw_.beginFrame();
    return drawMechanicalBrick(renderer_, model_, date_, frame, safe_) ? CD_OK : CD_ERROR_ARGUMENT;
}

void BrickInstance::input(const CdInput& input) {
    if (safe_.width <= 12 || safe_.height <= 12) {
        return;
    }
    const auto view = renderer_.view(safe_);
    const auto size = renderer_.size();
    if (input.x < view.origin.x || input.y < view.origin.y ||
        input.x > view.origin.x + (size.width + view.extension) * view.scale ||
        input.y > view.origin.y + size.height * view.scale) {
        return;
    }
    if (!frozen() && input.kind == CD_INPUT_DOUBLE_CLICK && (input.buttons & CD_BUTTON_LEFT)) {
        model_.replay();
        schedule();
        redraw_.invalidate();
    }
}

void BrickInstance::layoutChanged(const CdLayout& layout) {
    if (!std::isfinite(layout.logical_width) || !std::isfinite(layout.logical_height) || layout.logical_width <= 0 ||
        layout.logical_height <= 0) {
        return;
    }
    const auto safe = layout.safe_content;
    safe_ = std::isfinite(safe.x) && std::isfinite(safe.y) && std::isfinite(safe.width) && std::isfinite(safe.height) &&
                    safe.width > 0 && safe.height > 0
                ? safe
                : CdRect{0, 0, layout.logical_width, layout.logical_height};
    redraw_.invalidate();
}

void BrickInstance::setPaused(bool paused) {
    hidden_ = paused;
    renderer_.pause(paused);
    updates_.pause(paused);
    redraw_.pause(paused);
    model_.settle();
    if (!paused) {
        synchronize(false);
        redraw_.invalidate();
    }
    schedule();
}

CdResult BrickInstance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    const auto result = next.apply(values, count);
    if (result != CD_OK) {
        return result;
    }
    const bool motionChanged = next.at("animate").integer != settings.at("animate").integer ||
                               next.at("reduced_motion").integer != settings.at("reduced_motion").integer;
    settings = std::move(next);
    model_.setChipCount(unsigned(settings.at("debris_count").integer));
    if (motionChanged) {
        model_.settle();
        synchronize(false);
    }
    schedule();
    redraw_.invalidate();
    return CD_OK;
}

void BrickInstance::invalidate() {
    redraw_.invalidate();
}
}  // namespace mechanicaldesk
