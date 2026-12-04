#pragma once

#include <sdk/PluginApi.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace cdsdk {
struct WidgetAppearance;
}

namespace musicspectrum {
enum class Kind;
struct View;
struct PrismCaption;
struct RhythmFrame;
cdsdk::WidgetAppearance spectrumPalette(Kind kind, const cdsdk::WidgetAppearance& source);

uint32_t spectrumGradient(const cdsdk::WidgetAppearance& style, uint32_t end, double position);

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    bool receiveCover(const CdMediaInfo& media);
    bool advanceOrbitScore(std::span<const float> bands, double seconds, double gain);
    void setOrbitScoreLight(bool light);
    bool advanceDotWave(const View& view, double seconds);
    void configure(const cdsdk::WidgetAppearance& appearance, std::optional<uint32_t> gradientEnd = 0xFF74B6FFu,
                   bool randomPalette = true);
    bool render(Kind kind, const View& view, const CdFrame& frame, CdRect safe = {},
                const RhythmFrame* rhythm = nullptr, uint32_t layoutRows = 0, const PrismCaption* caption = nullptr,
                uint32_t layoutCells = 0);
    bool save(const std::wstring& path, const CdFrame& frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace musicspectrum
