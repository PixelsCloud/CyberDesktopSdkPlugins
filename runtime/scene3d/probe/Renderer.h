#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;

namespace cd::scene3d::probe {

struct AdapterInfo {
    std::wstring name;
    std::uint32_t luidLow = 0;
    std::int32_t luidHigh = 0;
    std::uint32_t featureLevel = 0;
    bool debugLayer = false;
};

// M0 fixture, deliberately separate from the future public scene service ABI.
// The renderer and its borrowed native interfaces stay on the creating thread.
class Renderer final {
public:
    explicit Renderer(std::uint32_t size);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void render(float angle, bool reverseOrder = false, bool depthEnabled = true, bool shadowsEnabled = true);
    const AdapterInfo& adapter() const;
    std::uint32_t size() const;

    // Borrowed platform boundaries, valid only until this renderer is destroyed.
    ID3D11Device* device() const;
    ID3D11DeviceContext* context() const;
    ID3D11Texture2D* output() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cd::scene3d::probe
