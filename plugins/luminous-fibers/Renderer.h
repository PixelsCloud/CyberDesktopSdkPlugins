#pragma once

#include <sdk/PluginApi.h>

#include <memory>
#include <string>
#include <string_view>

namespace cdsdk {
struct WidgetAppearance;
}

namespace luminousfibers {
struct Frame;
cdsdk::WidgetAppearance palette(std::string_view theme);

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    void configure(const cdsdk::WidgetAppearance& appearance, double glow = 1, bool colored = true);
    bool render(const Frame& fibers, const CdFrame& frame, CdRect safe = {});
    bool save(const std::wstring& filename, const CdFrame& frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace luminousfibers
