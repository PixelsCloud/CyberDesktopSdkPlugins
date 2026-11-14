#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
struct ID3D11RenderTargetView;

namespace cd::renderbridge {
class ProducerPool final {
public:
    ProducerPool();
    ~ProducerPool();
    // Adopts the three duplicated handles and closes every handle on all paths.
    bool open(ID3D11Device* device, const std::array<std::uint64_t, 3>& handles, unsigned width, unsigned height,
              unsigned dxgiFormat);
    int acquire(int slot);  // 1 acquired; 0 busy; -1 failed. Always zero timeout.
    bool publish(ID3D11DeviceContext* context, int slot, std::uint64_t sequence);
    bool acknowledge(int slot, std::uint64_t sequence);
    ID3D11Texture2D* texture(int slot) const;
    ID3D11RenderTargetView* target(int slot) const;
    const std::string& error() const;
    bool full() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::renderbridge
