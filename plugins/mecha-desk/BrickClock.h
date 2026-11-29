#pragma once

#include <array>
#include <cstdint>
#include <ctime>

#include "plugins/brick-clock/Clock.h"
#include "plugins/mecha-desk/Skin.h"

namespace aeris_brick {
using namespace brickclock;

class Renderer {
public:
    explicit Renderer(const CdCreateContext&);
    void pause(bool);
    aerisskin::View view(CdRect);
    void draw(cybercanvas::Canvas&, const Model&, const std::string&, const std::tm&);

private:
    aerisskin::Skin skin_;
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
    bool hidden_ = false;
};
}  // namespace aeris_brick
