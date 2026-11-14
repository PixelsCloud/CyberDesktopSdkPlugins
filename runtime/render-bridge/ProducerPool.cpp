#include "runtime/render-bridge/ProducerPool.h"

#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <thread>

namespace cd::renderbridge {
namespace {
using Microsoft::WRL::ComPtr;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
}  // namespace

struct ProducerPool::Impl {
    struct Slot {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<IDXGIKeyedMutex> mutex;
        std::uint64_t sequence = 0;
        bool owned = false;
    };

    std::array<Slot, 3> slots;
    std::thread::id owner = std::this_thread::get_id();
    std::uint64_t sequence = 0;
    std::string error;

    bool fail(const char* message);
};

bool ProducerPool::Impl::fail(const char* message) {
    error = message;
    return false;
}

ProducerPool::ProducerPool() : impl_(std::make_unique<Impl>()) {}

ProducerPool::~ProducerPool() {
    for (auto& slot : impl_->slots) {
        if (slot.owned) {
            slot.mutex->ReleaseSync(0);
        }
    }
}

bool ProducerPool::open(ID3D11Device* device, const std::array<std::uint64_t, 3>& handles, unsigned width,
                        unsigned height, unsigned format) {
    std::array<Handle, 3> owned{{{nullptr, &CloseHandle}, {nullptr, &CloseHandle}, {nullptr, &CloseHandle}}};
    for (std::size_t index = 0; index < handles.size(); ++index) {
        bool duplicate = false;
        for (std::size_t previous = 0; previous < index; ++previous) {
            duplicate |= handles[index] == handles[previous];
        }
        if (!duplicate) {
            owned[index].reset(reinterpret_cast<HANDLE>(handles[index]));
        }
    }
    ComPtr<ID3D11Device1> device1;
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&device1))) ||
        impl_->owner != std::this_thread::get_id() || impl_->slots[0].texture) {
        return impl_->fail("Invalid producer device, owner thread or pool state");
    }
    for (std::size_t index = 0; index < handles.size(); ++index) {
        auto& slot = impl_->slots[index];
        if (!owned[index] || FAILED(device1->OpenSharedResource1(owned[index].get(), IID_PPV_ARGS(&slot.texture))) ||
            FAILED(slot.texture.As(&slot.mutex))) {
            return impl_->fail("Cannot open a shared GPU producer surface");
        }
        D3D11_TEXTURE2D_DESC description{};
        slot.texture->GetDesc(&description);
        if (description.Width != width || description.Height != height ||
            description.Format != static_cast<DXGI_FORMAT>(format) || description.ArraySize != 1 ||
            description.MipLevels != 1 || description.SampleDesc.Count != 1 ||
            description.Usage != D3D11_USAGE_DEFAULT ||
            (description.MiscFlags & (D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX)) !=
                (D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX) ||
            FAILED(device->CreateRenderTargetView(slot.texture.Get(), nullptr, &slot.target))) {
            return impl_->fail("Shared GPU producer surface contract mismatch");
        }
    }
    return true;
}

int ProducerPool::acquire(int index) {
    if (index < 0 || index >= 3 || impl_->owner != std::this_thread::get_id()) {
        impl_->fail("Invalid producer slot or owner thread");
        return -1;
    }
    auto& slot = impl_->slots[index];
    if (slot.sequence || slot.owned) {
        return 0;
    }
    if (!slot.mutex) {
        impl_->fail("Producer surface is not initialized");
        return -1;
    }
    const auto acquired = slot.mutex->AcquireSync(0, 0);
    if (acquired == WAIT_TIMEOUT) {
        return 0;
    }
    if (acquired != S_OK) {
        impl_->fail("Producer keyed mutex acquisition failed");
        return -1;
    }
    slot.owned = true;
    return 1;
}

bool ProducerPool::publish(ID3D11DeviceContext* context, int index, std::uint64_t sequence) {
    if (!context || index < 0 || index >= 3 || sequence <= impl_->sequence || !impl_->slots[index].owned) {
        return impl_->fail("Invalid GPU publication sequence or slot");
    }
    auto& slot = impl_->slots[index];
    if (FAILED(slot.mutex->ReleaseSync(1))) {
        return impl_->fail("Producer keyed mutex publication failed");
    }
    context->Flush();
    slot.owned = false;
    slot.sequence = sequence;
    impl_->sequence = sequence;
    return true;
}

bool ProducerPool::acknowledge(int index, std::uint64_t sequence) {
    if (index < 0 || index >= 3 || !impl_->slots[index].sequence ||
        (sequence && impl_->slots[index].sequence != sequence)) {
        return impl_->fail("Invalid GPU producer acknowledgement");
    }
    impl_->slots[index].sequence = 0;
    return true;
}

ID3D11Texture2D* ProducerPool::texture(int index) const {
    return impl_->slots.at(index).texture.Get();
}

ID3D11RenderTargetView* ProducerPool::target(int index) const {
    return impl_->slots.at(index).target.Get();
}

const std::string& ProducerPool::error() const {
    return impl_->error;
}

bool ProducerPool::full() const {
    return std::all_of(impl_->slots.begin(), impl_->slots.end(), [](const auto& slot) {
        return slot.sequence != 0;
    });
}
}  // namespace cd::renderbridge
