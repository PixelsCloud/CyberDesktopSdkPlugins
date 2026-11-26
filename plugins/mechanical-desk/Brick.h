#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "plugins/brick-clock/Clock.h"
#include "plugins/mechanical-desk/Skin.h"

namespace mechanicaldesk {
struct BrickDate {
    std::wstring year;
    std::wstring monthDay;
};

bool drawMechanicalBrick(Skin& skin, const brickclock::Model& model, const BrickDate& date, const CdFrame& frame,
                         CdRect safe);

class BrickInstance {
public:
    explicit BrickInstance(const CdCreateContext& context);
    ~BrickInstance();
    cdsdk::Settings settings;
    CdResult render(const CdFrame& frame);
    void input(const CdInput& event);
    void layoutChanged(const CdLayout& layout);
    void setPaused(bool paused);
    CdResult applySettings(const CdSettingValue* values, uint32_t count);
    void invalidate();

    std::array<uint64_t, 4> physicsCounters() const;

private:
    bool synchronize(bool animate);
    bool frozen() const;
    void schedule();
    brickclock::Model model_;
    Skin renderer_;
    cdsdk::Environment environment_;
    cdsdk::RedrawRequests redraw_;
    cdsdk::UpdateLoop updates_;
    CdRect safe_{};
    std::optional<uint64_t> lastSecond_;
    BrickDate date_;
    int lastDate_ = -1;
    bool hidden_ = false;
};
}  // namespace mechanicaldesk
