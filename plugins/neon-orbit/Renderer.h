#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct CdCreateContext;
struct CdFrame;
struct CdRect;

namespace neonorbit {
struct State;

struct Appearance {
    uint32_t color = 0xEDADFFFF;
    unsigned triangles = 36;
    double glow = 1;
    bool stars = true, water = true, background = true;
    bool lightPanel = false;
};

class Renderer final {
public:
    Renderer();
    ~Renderer();
    void bind(const CdCreateContext& context);
    bool render(const State& state, const Appearance& appearance, const CdFrame& frame, const CdRect& safe);
    bool save(const std::wstring& path, const CdFrame& frame);
    void release();
    bool gpuGlow() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace neonorbit
