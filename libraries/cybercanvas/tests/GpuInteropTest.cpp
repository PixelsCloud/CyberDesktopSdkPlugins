#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/MemoryBudget.h>
#include <CyberCanvas/Native.h>
#include <CyberCanvas/ResourceAccount.h>
#include <d3d11.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
using cybercanvas::ComPtr;

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Device {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;

    Device() {
        cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device,
                                               nullptr, &context));
    }
};

ID3D11ShaderResourceView* paint(cybercanvas::GpuSurface& surface, Device& device, uint32_t width = 132,
                                uint32_t height = 165, double dpi = 1.5) {
    return surface.render(device.device.Get(), device.context.Get(), width, height, dpi,
                          [](ID2D1RenderTarget* target, bool) {
                              target->Clear(D2D1::ColorF(1, 0, 0, 1));
                              return true;
                          });
}

void checkPixels(cybercanvas::GpuSurface& surface, Device& device, bool blue = false) {
    check(surface.view() != nullptr, "missing retained output");
    ComPtr<ID3D11Resource> resource;
    surface.view()->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    cybercanvas::require(resource.As(&texture));
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    cybercanvas::require(device.device->CreateTexture2D(&description, nullptr, &staging));
    device.context->CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    cybercanvas::require(device.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    const auto* pixel = static_cast<const uint8_t*>(mapped.pData) + size_t(description.Height / 2) * mapped.RowPitch +
                        (description.Width / 2) * 4;
    const bool correct =
        pixel[0] == (blue ? 255 : 0) && pixel[1] == 0 && pixel[2] == (blue ? 0 : 255) && pixel[3] == 255;
    device.context->Unmap(staging.Get(), 0);
    check(correct, "output pixels changed after shared-context recovery");
}
}  // namespace

int main() try {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    Device device;
    {
        cybercanvas::GpuSurface surface;
        check(!surface.nativePass(nullptr,
                                  [](void*, ID3D11Device*, ID3D11DeviceContext*, ID3D11RenderTargetView*) {
                                      return true;
                                  }),
              "native pass outside render callback must be rejected");
        device.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP);
        uintptr_t recorderIdentity = 0;
        const auto draw = [&](bool fail) {
            struct Request {
                bool fail;
                uintptr_t& recorder;
            } request{fail, recorderIdentity};
            return surface.render(
                device.device.Get(), device.context.Get(), 132, 165, 1.5, [&](ID2D1RenderTarget* target, bool) {
                    target->Clear(D2D1::ColorF(1, 0, 0, 1));
                    return surface.nativePass(&request, [](void* context, ID3D11Device*, ID3D11DeviceContext* immediate,
                                                           ID3D11RenderTargetView* target) {
                        auto& request = *static_cast<Request*>(context);
                        request.recorder = reinterpret_cast<uintptr_t>(immediate);
                        check(immediate->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED,
                              "native pass must not expose the immediate context");
                        immediate->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        if (request.fail) {
                            throw std::runtime_error("test native callback failure");
                        }
                        const float blue[4]{0, 0, 1, 1};
                        immediate->ClearRenderTargetView(target, blue);
                        return true;
                    });
                });
        };
        check(draw(false) != nullptr, "native pass failed");
        checkPixels(surface, device, true);
        D3D11_PRIMITIVE_TOPOLOGY restored;
        device.context->IAGetPrimitiveTopology(&restored);
        check(restored == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP, "native pass damaged caller pipeline state");
        check(draw(true) == nullptr, "native callback exception was not contained");
        device.context->IAGetPrimitiveTopology(&restored);
        check(restored == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP, "native failure damaged caller pipeline state");
        check(paint(surface, device) != nullptr, "Direct2D did not recover after native failure");
        checkPixels(surface, device);
        {
            cybercanvas::GpuBatch batch(device.device.Get(), device.context.Get());
            cybercanvas::GpuSurface sibling;
            check(draw(false) != nullptr, "batched native pass failed");
            check(paint(sibling, device) != nullptr, "D2D sibling after queued native pass failed");
            check(sibling.render(device.device.Get(), device.context.Get(), 132, 165, 1.5,
                                 [&](ID2D1RenderTarget*, bool) {
                                     return sibling.nativePass(&recorderIdentity, [](void* context, ID3D11Device*,
                                                                                     ID3D11DeviceContext* commands,
                                                                                     ID3D11RenderTargetView* target) {
                                         check(
                                             *static_cast<uintptr_t*>(context) == reinterpret_cast<uintptr_t>(commands),
                                             "widget surfaces must share one deferred recorder per device/thread");
                                         const float red[4]{1, 0, 0, 1};
                                         commands->ClearRenderTargetView(target, red);
                                         return true;
                                     });
                                 }) != nullptr,
                  "shared native recorder failed on sibling output");
            check(draw(false) != nullptr, "repeated output inside one batch failed");
            check(batch.finish(), "native batch finish failed");
            checkPixels(surface, device, true);
            checkPixels(sibling, device);
        }
    }
    cybercanvas::MemoryBudget budget(8 * 1024 * 1024);
    const cybercanvas::ResourceAccount account{
        &budget, [](void* context, uint64_t bytes) -> void* {
            auto lease = cybercanvas::makeMemoryLease(static_cast<cybercanvas::MemoryBudget*>(context)->reserve(bytes));
            return lease.Detach();
        }};
    std::array<cybercanvas::GpuSurface, 4> surfaces;
    for (auto& surface : surfaces) {
        surface.resourceAccount(account);
        check(paint(surface, device) != nullptr, "initial shared surface render failed");
    }
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 1000; ++frame) {
        check(paint(surfaces[0], device) != nullptr, "warm render failed");
    }
    const double submission =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    std::cout << "Warm CPU submission: " << submission / 1000 << " us/frame (not GPU timing)" << std::endl;

    check(surfaces[0].retireIdleResources(0), "idle shared context was not retired");
    checkPixels(surfaces[1], device);
    {
        cybercanvas::GpuSurface added;
        added.resourceAccount(account);
        check(paint(added, device) != nullptr, "new surface after idle retirement failed");
        checkPixels(added, device);
    }
    for (int cycle = 0; cycle < 40; ++cycle) {
        auto& surface = surfaces[cycle % surfaces.size()];
        const bool compact = (cycle / surfaces.size()) % 2 != 0;
        const uint32_t width = compact ? 120 : 176;
        const uint32_t height = width * 5 / 4;
        check(surface.retireIdleResources(0), "repeated idle retirement failed");
        check(paint(surface, device, width, height, compact ? 1.5 : 2) != nullptr,
              "resize or DPI recovery after idle retirement failed");
        checkPixels(surface, device);
        checkPixels(surfaces[(cycle + 1) % surfaces.size()], device);
    }
    {
        cybercanvas::GpuBatch outer(device.device.Get(), device.context.Get());
        check(paint(surfaces[0], device) != nullptr, "batch first render failed");
        check(!surfaces[0].retireIdleResources(0), "active batch context was retired");
        surfaces[1].reset();
        cybercanvas::GpuBatch nested(device.device.Get(), device.context.Get());
        check(paint(surfaces[1], device) != nullptr, "batch sibling reset recovery failed");
        check(nested.finish() && outer.finish(), "batch finish failed");
        checkPixels(surfaces[0], device);
        checkPixels(surfaces[1], device);
    }
    {
        Device replacement;
        check(paint(surfaces[0], replacement) != nullptr, "device replacement failed");
        checkPixels(surfaces[0], replacement);
    }
    for (auto& surface : surfaces) {
        surface.reset();
    }
    // Release test-owned pipeline references and submit deferred D3D deletions
    // before checking accounting; this is not a production draw-path flush.
    device.context->ClearState();
    device.context->Flush();
    std::cout << "Final output bytes=" << budget.used() << ", peak=" << budget.peak() << std::endl;
    check(budget.used() == 0, "output budget leaked after final reset");
    check(budget.peak() < 1024 * 1024, "shared surface recovery exceeded the output budget");
    std::cout << "PASS: idle recovery, new/shared surfaces, 40 resize/DPI cycles, nested batches, device replacement; "
              << "retained output bytes=" << budget.used() << ", peak=" << budget.peak() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
