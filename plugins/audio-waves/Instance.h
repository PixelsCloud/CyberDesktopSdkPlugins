#pragma once

#include <sdk/Settings.h>

#include <memory>
#include <span>
#include <vector>

namespace cd::audiowaves {
class Instance final {
public:
    explicit Instance(const CdCreateContext& context);
    ~Instance();
    CdResult render(const CdFrame& frame);
    void layoutChanged(const CdLayout& layout);
    void input(const CdInput& event);
    void setPaused(bool paused);
    CdResult applySettings(const CdSettingValue* values, uint32_t count);
    std::vector<uint8_t> saveState();
    CdResult restoreState(std::span<const uint8_t> bytes);
    void invalidate();
    cdsdk::Settings settings;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    CdResult configure(const cdsdk::Settings& values);
    void subscribe();
    void submit();
    void releaseGesture();
    void trace();
};
}  // namespace cd::audiowaves
