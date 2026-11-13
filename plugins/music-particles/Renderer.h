#pragma once

#include <sdk/PluginApi.h>

#include <memory>
#include <string>

namespace cdsdk {
struct WidgetAppearance;
}

namespace musicparticles {
enum class Kind;
struct Frame;
cdsdk::WidgetAppearance particlePalette(Kind kind, const cdsdk::WidgetAppearance& source);

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    void configure(const cdsdk::WidgetAppearance& appearance, bool shaded = true);
    bool render(Kind kind, const Frame& particles, const CdFrame& frame, CdRect safe = {});
    bool save(const std::wstring& path, const CdFrame& frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicparticles
