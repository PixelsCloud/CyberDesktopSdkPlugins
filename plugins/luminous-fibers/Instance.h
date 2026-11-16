#pragma once

#include <sdk/PluginApi.h>
#include <sdk/Settings.h>

#include <memory>

namespace luminousfibers {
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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace luminousfibers
