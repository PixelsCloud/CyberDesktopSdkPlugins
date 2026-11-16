#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct CdCreateContext;
struct CdFrame;
struct CdRect;

namespace cdsdk {
struct WidgetAppearance;
}

namespace fountains {
enum class Kind;
struct Frame;

cdsdk::WidgetAppearance fountainPalette(Kind kind, const cdsdk::WidgetAppearance& source);

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    void configure(const cdsdk::WidgetAppearance& appearance, bool tonal, bool coloredLights = true,
                   bool wholeLights = false);
    bool render(Kind kind, const Frame& particles, const CdFrame& frame, const CdRect& safe, uint64_t monotonicNs = 0);
    bool save(const std::wstring& path, const CdFrame& frame);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace fountains
