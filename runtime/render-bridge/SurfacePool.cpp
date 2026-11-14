#include "runtime/render-bridge/SurfacePool.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <thread>
#include <utility>

namespace cd::renderbridge {
namespace {
using Microsoft::WRL::ComPtr;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr GUID kMemoryLeaseId{0x4036d5ee, 0x1d44, 0x481b, {0xae, 0x58, 0x5a, 0x51, 0xf9, 0xf1, 0x2c, 0x02}};
constexpr GUID kLifetimeId{0xe9486ae1, 0xd007, 0x434a, {0x88, 0x92, 0xac, 0x81, 0x75, 0x61, 0xac, 0x43}};

class Lifetime final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IUnknown> {
public:
    explicit Lifetime(std::shared_ptr<void> lifetime);

private:
    std::shared_ptr<void> value_;
};

Lifetime::Lifetime(std::shared_ptr<void> lifetime) : value_(std::move(lifetime)) {}
}  // namespace

struct SurfacePool::Impl {
    struct Slot {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGIKeyedMutex> mutex;
        Handle handle{nullptr, &CloseHandle};
        std::uint64_t sequence = 0;
        std::uint64_t input = 0;
        bool pending = false;
    };

    std::thread::id owner = std::this_thread::get_id();
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> retained;
    ComPtr<ID3D11ShaderResourceView> view;
    std::array<Slot, 3> slots;
    unsigned width = 0, height = 0;
    std::uint64_t announced = 0, adopted = 0, allocation = 0;
    std::string error;
    void* account = nullptr;
    void* (*reserve)(void*, std::uint64_t) = nullptr;

    bool fail(const char* message);
};

bool SurfacePool::Impl::fail(const char* message) {
    error = message;
    return false;
}

SurfacePool::SurfacePool() : impl_(std::make_unique<Impl>()) {}

SurfacePool::~SurfacePool() = default;

void SurfacePool::clear() {
    for (auto& slot : impl_->slots) {
        slot = {};
    }
    impl_->view.Reset();
    impl_->retained.Reset();
    impl_->device.Reset();
    impl_->width = impl_->height = 0;
    impl_->announced = impl_->adopted = impl_->allocation = 0;
}

bool SurfacePool::reset(ID3D11Device* device, unsigned width, unsigned height, unsigned dxgiFormat) {
    clear();
    auto& state = *impl_;
    state.error.clear();
    if (state.owner != std::this_thread::get_id() || !device || !width || !height || width > 4096 || height > 4096 ||
        std::uint64_t(width) * height > 8ull * 1024 * 1024 ||
        (dxgiFormat != DXGI_FORMAT_R8G8B8A8_UNORM && dxgiFormat != DXGI_FORMAT_B8G8R8A8_UNORM)) {
        return state.fail("Invalid shared surface contract or owner thread");
    }
    state.device = device;
    auto lease = [&state, width, height]() {
        ComPtr<IUnknown> result;
        if (state.reserve) {
            result.Attach(static_cast<IUnknown*>(state.reserve(state.account, std::uint64_t(width) * height * 4)));
        }
        return result;
    };
    auto retainedLease = lease();
    if (state.reserve && !retainedLease) {
        return state.fail("Retained GPU output exceeds the rendering budget");
    }
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
    description.Format = static_cast<DXGI_FORMAT>(dxgiFormat);
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(device->CreateTexture2D(&description, nullptr, &state.retained)) ||
        FAILED(device->CreateShaderResourceView(state.retained.Get(), nullptr, &state.view)) ||
        (retainedLease && FAILED(state.retained->SetPrivateDataInterface(kMemoryLeaseId, retainedLease.Get())))) {
        clear();
        return state.fail("Cannot allocate retained GPU output");
    }
    description.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    for (auto& slot : state.slots) {
        auto sharedLease = lease();
        if (state.reserve && !sharedLease) {
            clear();
            return state.fail("Shared GPU output exceeds the rendering budget");
        }
        ComPtr<IDXGIResource1> resource;
        HANDLE handle = nullptr;
        if (FAILED(device->CreateTexture2D(&description, nullptr, &slot.texture)) ||
            FAILED(slot.texture.As(&slot.mutex)) || FAILED(slot.texture.As(&resource)) ||
            FAILED(resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                nullptr, &handle)) ||
            (sharedLease && FAILED(slot.texture->SetPrivateDataInterface(kMemoryLeaseId, sharedLease.Get())))) {
            if (handle) {
                CloseHandle(handle);
            }
            clear();
            return state.fail("Cannot allocate shared GPU output pool");
        }
        slot.handle.reset(handle);
    }
    state.width = width;
    state.height = height;
    state.allocation = std::uint64_t(width) * height * 4 * 4;
    return true;
}

bool SurfacePool::matches(ID3D11Device* device, unsigned width, unsigned height) const {
    return impl_->device.Get() == device && impl_->width == width && impl_->height == height && impl_->view;
}

bool SurfacePool::duplicateHandles(void* childProcess, std::array<std::uint64_t, 3>& output) {
    auto& state = *impl_;
    output = {};
    for (std::size_t index = 0; index < state.slots.size(); ++index) {
        HANDLE duplicate = nullptr;
        if (!state.slots[index].handle || !DuplicateHandle(GetCurrentProcess(), state.slots[index].handle.get(),
                                                           childProcess, &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            // Close already-created remote handles without waiting for the child.
            for (auto value : output) {
                if (value) {
                    HANDLE local = nullptr;
                    if (DuplicateHandle(childProcess, reinterpret_cast<HANDLE>(value), GetCurrentProcess(), &local, 0,
                                        FALSE, DUPLICATE_CLOSE_SOURCE | DUPLICATE_SAME_ACCESS)) {
                        CloseHandle(local);
                    }
                }
            }
            output = {};
            return state.fail("GPU surface handle transfer failed");
        }
        output[index] = reinterpret_cast<std::uintptr_t>(duplicate);
    }
    return true;
}

bool SurfacePool::enqueue(int slot, std::uint64_t sequence, std::uint64_t input) {
    auto& state = *impl_;
    if (slot < 0 || slot >= 3 || sequence <= state.announced || state.slots[slot].pending) {
        return state.fail("Invalid GPU frame sequence or slot reuse");
    }
    state.announced = sequence;
    state.slots[slot].sequence = sequence;
    state.slots[slot].input = input;
    state.slots[slot].pending = true;
    return true;
}

Adoption SurfacePool::adopt(ID3D11DeviceContext* context) {
    Adoption result;
    auto& state = *impl_;
    if (!context || state.owner != std::this_thread::get_id()) {
        state.fail("GPU adoption outside its owner thread");
        result.failed = true;
        return result;
    }
    ComPtr<ID3D11Device> actualDevice;
    context->GetDevice(&actualDevice);
    if (actualDevice.Get() != state.device.Get()) {
        state.fail("GPU adoption context belongs to another device");
        result.failed = true;
        return result;
    }
    std::array<int, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&](int first, int second) {
        return state.slots[first].sequence > state.slots[second].sequence;
    });
    for (const int index : order) {
        auto& slot = state.slots[index];
        if (!slot.pending) {
            continue;
        }
        const auto acquired = slot.mutex->AcquireSync(1, 0);
        if (acquired == WAIT_TIMEOUT) {
            result.pending = true;
            continue;
        }
        if (acquired != S_OK) {
            state.fail("Shared GPU surface synchronization lost");
            result.failed = true;
            return result;
        }
        const bool copy = !result.changed && slot.sequence > state.adopted;
        if (copy) {
            context->CopyResource(state.retained.Get(), slot.texture.Get());
            state.adopted = slot.sequence;
            result.changed = true;
        }
        const HRESULT released = slot.mutex->ReleaseSync(0);
        if (FAILED(released)) {
            state.fail("Shared GPU surface release failed");
            result.failed = true;
            return result;
        }
        result.retired[result.count++] = {index, slot.sequence, slot.input, copy};
        slot.pending = false;
    }
    if (result.count) {
        context->Flush();
    }
    return result;
}

ID3D11ShaderResourceView* SurfacePool::view() const {
    return impl_->adopted ? impl_->view.Get() : nullptr;
}

bool SurfacePool::full() const {
    return std::all_of(impl_->slots.begin(), impl_->slots.end(), [](const auto& slot) {
        return slot.pending;
    });
}

bool SurfacePool::pending() const {
    return std::any_of(impl_->slots.begin(), impl_->slots.end(), [](const auto& slot) {
        return slot.pending;
    });
}

std::uint64_t SurfacePool::bytes() const {
    return impl_->allocation;
}

const std::string& SurfacePool::error() const {
    return impl_->error;
}

void SurfacePool::resourceAccount(void* context, void* (*reserve)(void*, std::uint64_t)) {
    impl_->account = context;
    impl_->reserve = reserve;
}

bool SurfacePool::holdLifetime(std::shared_ptr<void> lifetime) {
    if (impl_->retained) {
        auto lease = Microsoft::WRL::Make<Lifetime>(std::move(lifetime));
        if (!lease || FAILED(impl_->retained->SetPrivateDataInterface(kLifetimeId, lease.Get()))) {
            return impl_->fail("Cannot retain the GPU pool admission lease");
        }
    }
    return impl_->retained != nullptr;
}

}  // namespace cd::renderbridge
