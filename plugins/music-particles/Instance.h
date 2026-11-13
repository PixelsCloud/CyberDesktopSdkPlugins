#pragma once

#include <sdk/PluginApi.h>
#include <sdk/Settings.h>

#include <array>
#include <memory>

namespace musicparticles {
class Instance final {
public:
    explicit Instance(const CdCreateContext& context);
    ~Instance();
    cdsdk::Settings settings;
    CdResult render(const CdFrame& frame);
    void layoutChanged(const CdLayout& layout);
    void setPaused(bool paused);
    CdResult applySettings(const CdSettingValue* values, uint32_t count);
    void invalidate();
    std::array<uint64_t, 4> physicsCounters() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicparticles
