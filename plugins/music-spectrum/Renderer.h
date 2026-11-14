#pragma once

#include <sdk/PluginApi.h>

#include <memory>
#include <string>

namespace cdsdk {
struct WidgetAppearance;
}

namespace musicspectrum {
enum class Kind;
struct View;
struct RhythmFrame;
cdsdk::WidgetAppearance spectrumPalette(Kind kind, const cdsdk::WidgetAppearance& source);

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    void configure(const cdsdk::WidgetAppearance& appearance);
    bool render(Kind kind, const View& view, const CdFrame& frame, CdRect safe = {},
                const RhythmFrame* rhythm = nullptr, uint32_t layoutRows = 0);
    bool save(const std::wstring& path, const CdFrame& frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicspectrum
