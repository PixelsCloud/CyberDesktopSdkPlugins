#pragma once
#include <memory>
#include <utility>

#include "CyberCanvas/ResourceAccount.h"
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;
struct ID3D11RenderTargetView;

namespace cybercanvas {
// Finish pending Canvas commands before entering an external D3D pass.
bool finishDrawingDevice(ID3D11Device* device) noexcept;

// Begin, finish and destroy on the same render thread. Pending targets are
// borrowed only within that thread's synchronous draw batch.
class GpuBatch final {
public:
    GpuBatch(ID3D11Device* device, ID3D11DeviceContext* context) noexcept;
    ~GpuBatch();
    bool finish() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Render-thread-affine: render, reset, retirement and destruction must be
// serialized on the owning render thread. Paint callbacks run synchronously;
// their borrowed target must not escape the callback/batch lifetime.
class GpuSurface {
public:
    using NativePaint = bool (*)(void*, ID3D11Device*, ID3D11DeviceContext*, ID3D11RenderTargetView*);
    GpuSurface();

    ~GpuSurface();

    void resourceAccount(ResourceAccount account);

    bool matches(ID3D11Device* device, uint32_t width, uint32_t height) const;

    ID3D11ShaderResourceView* view() const;

    // Final operation inside a render callback, after balanced Canvas drawing.
    // Records on a deferred context. The host executes after D2D at the batch
    // boundary, restoring the entire D3D state before consuming the outputs.
    bool nativePass(void* context, NativePaint paint);

    template <typename Paint>
    ID3D11ShaderResourceView* render(ID3D11Device* device, ID3D11DeviceContext* context, uint32_t width,
                                     uint32_t height, double dpi, Paint&& paint) {
        auto callback = [&](ID2D1RenderTarget* target, bool batched) -> bool {
            return std::forward<Paint>(paint)(target, batched);
        };
        return renderImpl(device, context, width, height, dpi, &callback,
                          [](void* callbackContext, ID2D1RenderTarget* target, bool batched) -> bool {
                              return (*static_cast<decltype(callback)*>(callbackContext))(target, batched);
                          });
    }

    void reset();
    // Keeps output pixels. Retires the shared command context/state only after
    // the device's last drawing activity, so other active widgets stay warm.
    bool retireIdleResources(uint32_t milliseconds = 3000);

    GpuSurface(const GpuSurface&) = delete;

    GpuSurface& operator=(const GpuSurface&) = delete;

private:
    ID3D11ShaderResourceView* renderImpl(ID3D11Device* device, ID3D11DeviceContext* context, uint32_t width,
                                         uint32_t height, double dpi, void* callbackContext,
                                         bool (*paint)(void*, ID2D1RenderTarget*, bool));
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cybercanvas
