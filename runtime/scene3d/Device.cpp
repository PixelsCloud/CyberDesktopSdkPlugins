#include "runtime/scene3d/Device.h"

#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngineD3D11/interface/EngineFactoryD3D11.h>
#include <DiligentCore/Primitives/interface/DebugOutput.h>
#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <QString>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace cd::scene3d {
namespace {
using Microsoft::WRL::ComPtr;
std::atomic_uint engineErrors{0};
std::mutex messageMutex;
std::array<char, 4096> lastEngineError{};

void DILIGENT_CALL_TYPE engineMessage(Diligent::DEBUG_MESSAGE_SEVERITY severity, const char* text, const char*,
                                      const char*, int) {
    if (severity >= Diligent::DEBUG_MESSAGE_SEVERITY_ERROR) {
        std::lock_guard lock(messageMutex);
        std::snprintf(lastEngineError.data(), lastEngineError.size(), "%s", text ? text : "Unknown Diligent error");
        ++engineErrors;
    }
}

void require(bool success, const char* message) {
    if (!success) {
        throw std::runtime_error(message);
    }
}
}  // namespace

struct Device::Impl {
    std::thread::id owner = std::this_thread::get_id();
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> immediate;
    ComPtr<ID3D11InfoQueue> messages;
    Diligent::RefCntAutoPtr<Diligent::IRenderDevice> graphics;
    Diligent::RefCntAutoPtr<Diligent::IDeviceContext> context;
    std::string name;
    unsigned errorsAtCreation = engineErrors.load();
};

Device::Device(std::uint32_t low, std::int32_t high, bool diagnostics) : impl_(std::make_unique<Impl>()) {
    ComPtr<IDXGIFactory1> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))), "Scene3D DXGI factory creation failed");
    ComPtr<IDXGIAdapter1> selected;
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const auto enumerated = factory->EnumAdapters1(index, &adapter);
        if (enumerated == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        require(SUCCEEDED(enumerated), "Scene3D adapter enumeration failed");
        DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)), "Scene3D adapter description failed");
        if (!(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && description.AdapterLuid.LowPart == low &&
            description.AdapterLuid.HighPart == high) {
            selected = adapter;
            impl_->name = QString::fromWCharArray(description.Description).toUtf8().toStdString();
            break;
        }
    }
    require(selected != nullptr, "The Desktop hardware adapter is unavailable; software fallback is disabled");
    constexpr D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | (diagnostics ? D3D11_CREATE_DEVICE_DEBUG : 0);
    HRESULT created = D3D11CreateDevice(selected.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, &level, 1,
                                        D3D11_SDK_VERSION, &impl_->device, nullptr, &impl_->immediate);
    if (created == DXGI_ERROR_SDK_COMPONENT_MISSING && diagnostics) {
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        created = D3D11CreateDevice(selected.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, &level, 1,
                                    D3D11_SDK_VERSION, &impl_->device, nullptr, &impl_->immediate);
    }
    require(SUCCEEDED(created), "Scene3D hardware D3D11 FL11_0 device creation failed");
    if (flags & D3D11_CREATE_DEVICE_DEBUG) {
        require(SUCCEEDED(impl_->device.As(&impl_->messages)) && SUCCEEDED(impl_->messages->SetMessageCountLimit(256)),
                "Cannot bound Scene3D debug messages");
    }
    for (const auto format : {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_D32_FLOAT}) {
        UINT quality = 0;
        require(SUCCEEDED(impl_->device->CheckMultisampleQualityLevels(format, 4, &quality)) && quality,
                "Required Scene3D 4x MSAA is unsupported");
    }
    Diligent::EngineD3D11CreateInfo info;
    info.SetValidationLevel(diagnostics ? Diligent::VALIDATION_LEVEL_2 : Diligent::VALIDATION_LEVEL_DISABLED);
    auto* backendFactory = Diligent::GetEngineFactoryD3D11();
    backendFactory->SetBreakOnError(false);
    backendFactory->SetMessageCallback(engineMessage);
    backendFactory->AttachToD3D11Device(impl_->device.Get(), impl_->immediate.Get(), info, &impl_->graphics,
                                        &impl_->context);
    require(impl_->graphics && impl_->context, "Diligent could not attach to the Scene3D hardware device");
}

Device::~Device() = default;

ID3D11Device* Device::native() const {
    return impl_->device.Get();
}

ID3D11DeviceContext* Device::immediate() const {
    return impl_->immediate.Get();
}

Diligent::IRenderDevice* Device::graphics() const {
    return impl_->graphics;
}

Diligent::IDeviceContext* Device::context() const {
    return impl_->context;
}

const std::string& Device::name() const {
    return impl_->name;
}

void Device::validate() const {
    require(impl_->owner == std::this_thread::get_id(), "Scene3D device used on another thread");
    require(impl_->device->GetDeviceRemovedReason() == S_OK, "Scene3D device was removed");
    if (engineErrors.load() != impl_->errorsAtCreation) {
        std::lock_guard lock(messageMutex);
        throw std::runtime_error(lastEngineError.data());
    }
    if (!impl_->messages) {
        return;
    }
    require(impl_->messages->GetNumMessagesDiscardedByMessageCountLimit() == 0,
            "Scene3D debug message queue exceeded its bounded capacity");
    const auto count = impl_->messages->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 index = 0; index < count; ++index) {
        SIZE_T size = 0;
        require(SUCCEEDED(impl_->messages->GetMessage(index, nullptr, &size)) && size <= 65536,
                "Invalid Scene3D debug message size");
        auto storage = std::make_unique<std::byte[]>(size);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(storage.get());
        require(SUCCEEDED(impl_->messages->GetMessage(index, message, &size)), "Cannot read Scene3D debug message");
        if (message->Severity <= D3D11_MESSAGE_SEVERITY_ERROR) {
            throw std::runtime_error(message->pDescription);
        }
    }
    impl_->messages->ClearStoredMessages();
}

}  // namespace cd::scene3d
