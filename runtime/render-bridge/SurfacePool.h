#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace cd::renderbridge {

struct RetiredFrame {
    int slot = -1;
    std::uint64_t sequence = 0;
    std::uint64_t input = 0;
    bool adopted = false;
};

struct Adoption {
    std::array<RetiredFrame, 3> retired{};
    unsigned count = 0;
    bool changed = false;
    bool pending = false;
    bool failed = false;
};

// Owner-thread D3D11 bridge; holds COM references, shared NT handles and a
// retained frame. A call never waits for a keyed mutex or performs CPU readback.
class SurfacePool final {
public:
    SurfacePool();
    ~SurfacePool();
    SurfacePool(const SurfacePool&) = delete;
    SurfacePool& operator=(const SurfacePool&) = delete;

    bool reset(ID3D11Device* device, unsigned width, unsigned height, unsigned dxgiFormat);
    void clear();
    bool matches(ID3D11Device* device, unsigned width, unsigned height) const;
    bool duplicateHandles(void* childProcess, std::array<std::uint64_t, 3>& output);
    bool enqueue(int slot, std::uint64_t sequence, std::uint64_t input = 0);
    Adoption adopt(ID3D11DeviceContext* context);
    ID3D11ShaderResourceView* view() const;
    bool full() const;
    bool pending() const;
    std::uint64_t bytes() const;
    const std::string& error() const;
    void resourceAccount(void* context, void* (*reserve)(void*, std::uint64_t));
    bool holdLifetime(std::shared_ptr<void> lifetime);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cd::renderbridge
