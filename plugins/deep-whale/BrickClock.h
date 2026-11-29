#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "plugins/brick-clock/Clock.h"
#include "plugins/deep-whale/Skin.h"

namespace deep_brick {
using namespace brickclock;

class Renderer {
public:
    explicit Renderer(const CdCreateContext&);
    void pause(bool);
    whaleskin::View view(CdRect);
    void draw(cybercanvas::Canvas&, const Model&, const std::string&, const std::wstring& date,
              const std::wstring& weekday);

private:
    whaleskin::Skin skin_;
};

class Instance {
public:
    explicit Instance(const CdCreateContext& context);
    ~Instance();
    cdsdk::Settings settings;
    CdResult render(const CdFrame& frame);
    void input(const CdInput& input);
    void layoutChanged(const CdLayout& layout);
    void setPaused(bool paused);
    CdResult applySettings(const CdSettingValue* values, uint32_t count);
    void invalidate();

    std::array<uint64_t, 4> physicsCounters() const;

private:
    bool synchronize(bool animate);
    bool frozen() const;
    void schedule();
    Model model_;
    cdsdk::Canvas canvas_;
    Renderer renderer_;
    cdsdk::Environment environment_;
    cdsdk::RedrawRequests redraw_;
    cdsdk::UpdateLoop updates_;
    CdRect safe_{};
    std::optional<uint64_t> lastSecond_;
    int dateKey_ = 0;
    std::wstring date_, weekday_;
    bool hidden_ = false;
};
}  // namespace deep_brick
