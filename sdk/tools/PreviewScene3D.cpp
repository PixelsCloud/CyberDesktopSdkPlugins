#include "tools/PreviewScene3D.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QSize>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "runtime/scene3d/Session.h"
#include "runtime/scene3d/WorldProtocol.h"
#include "tools/PreviewEvents.h"

namespace cdsdk {
using Microsoft::WRL::ComPtr;

struct PreviewScene3D::Impl {
    PreviewEvents events;
    cd::scene3d::Session scene;
    std::filesystem::path root;
    std::function<void()> changed;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging;
    QImage retained;
    CdRect bounds{};
    QSize size;
    bool active = false, pending = false, interactive = false;
    uint64_t inputSequence = 0;
    uint64_t pendingEpoch = 0, capturedEpoch = 0;

    Impl(std::filesystem::path directory, std::function<void()> redraw)
        : root(std::move(directory)), changed(std::move(redraw)) {
        scene.onChanged = changed;
    }
};

PreviewScene3D::PreviewScene3D(std::filesystem::path root, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(std::move(root), std::move(changed))) {}

PreviewScene3D::~PreviewScene3D() = default;

CdResult PreviewScene3D::configure(const CdScene3DOptions* options) {
    return applyConfiguration(options, {}, {});
}

CdResult PreviewScene3D::configureWorld(const CdScene3DOptions* options, const char* json, uint32_t bytes) {
    if (!options) {
        return configure(nullptr);
    }
    if (options->struct_size < sizeof(*options)) {
        return CD_ERROR_ARGUMENT;
    }
    try {
        auto world = cd::scene3d::parseWorldConfiguration(json, bytes, QString::fromStdWString(impl_->root.wstring()));
        const auto state = world.take("state").toObject();
        auto configured = *options;
        configured.asset_path = "builtin:container";
        return applyConfiguration(&configured, world, state);
    } catch (const std::invalid_argument&) {
        return CD_ERROR_ARGUMENT;
    } catch (...) {
        return CD_ERROR_INTERNAL;
    }
}

CdResult PreviewScene3D::worldSnapshot(char* json, uint32_t capacity, uint32_t* needed) const {
    return cd::scene3d::worldSnapshot(impl_->scene.snapshot(), json, capacity, needed);
}

CdResult PreviewScene3D::worldCommand(const char* json, uint32_t bytes) {
    if (!impl_->active || impl_->scene.state() != CD_SCENE3D_READY ||
        impl_->scene.snapshot().value("hostPaused").toBool()) {
        return CD_ERROR_BUSY;
    }
    try {
        const auto command = cd::scene3d::parseWorldCommand(json, bytes);
        if (!cd::scene3d::worldCommandTargetsScene(impl_->scene.snapshot(), command)) {
            return CD_ERROR_ARGUMENT;
        }
        impl_->scene.worldCommand(command, ++impl_->inputSequence);
        return CD_OK;
    } catch (const std::invalid_argument&) {
        return CD_ERROR_ARGUMENT;
    } catch (...) {
        return CD_ERROR_INTERNAL;
    }
}

CdResult PreviewScene3D::applyConfiguration(const CdScene3DOptions* options, const QJsonObject& world,
                                            const QJsonObject& state) {
    if (!options) {
        impl_->scene.stop();
        impl_->active = false;
        impl_->staging.Reset();
        impl_->retained = {};
        impl_->pending = false;
        return CD_OK;
    }
    if (!options->asset_path || options->struct_size < sizeof(*options) ||
        strnlen_s(options->asset_path, 4097) > 4096 ||
        (options->animation && strnlen_s(options->animation, 257) > 256) || (options->flags & ~31u) ||
        (options->fps != 30 && options->fps != 60) || options->reserved || options->reserved2) {
        return CD_ERROR_ARGUMENT;
    }
    const auto& rect = options->bounds;
    for (double value : {rect.x, rect.y, rect.width, rect.height, options->yaw, options->pitch, options->distance,
                         options->animation_speed, double(options->metallic), double(options->roughness)}) {
        if (!std::isfinite(value)) {
            return CD_ERROR_ARGUMENT;
        }
    }
    if (rect.x < 0 || rect.y < 0 || rect.width <= 0 || rect.height <= 0 || rect.x + rect.width > 8192 ||
        rect.y + rect.height > 8192 || std::abs(options->yaw) > 1000 || std::abs(options->pitch) > 1.45 ||
        options->distance < 1.3 || options->distance > 20 || options->animation_speed < 0 ||
        options->animation_speed > 4 || options->metallic < 0 || options->metallic > 1 || options->roughness < .04 ||
        options->roughness > 1) {
        return CD_ERROR_ARGUMENT;
    }
    auto path = QString::fromUtf8(options->asset_path);
    if (!path.startsWith("builtin:")) {
        path = QDir(QString::fromStdWString(impl_->root.wstring())).absoluteFilePath(path);
    }
    impl_->bounds = rect;
    impl_->active = true;
    impl_->interactive = (options->flags & CD_SCENE3D_INTERACTIVE) != 0;
    impl_->scene.configure(path, {{"world", world},
                                  {"worldState", state},
                                  {"fps", int(options->fps)},
                                  {"animate", bool(options->flags & CD_SCENE3D_ANIMATE)},
                                  {"interactive", bool(options->flags & CD_SCENE3D_INTERACTIVE)},
                                  {"shadows", bool(options->flags & CD_SCENE3D_SHADOWS)},
                                  {"ibl", bool(options->flags & CD_SCENE3D_IBL)},
                                  {"paused", bool(options->flags & CD_SCENE3D_PAUSED)},
                                  {"animation", QString::fromUtf8(options->animation ? options->animation : "")},
                                  {"yaw", options->yaw},
                                  {"pitch", options->pitch},
                                  {"distance", options->distance},
                                  {"speed", options->animation_speed},
                                  {"metallic", options->metallic},
                                  {"roughness", options->roughness},
                                  {"color", QJsonArray{options->color.r / 255., options->color.g / 255.,
                                                       options->color.b / 255., options->color.a / 255.}}});
    return CD_OK;
}

CdResult PreviewScene3D::snapshot(CdScene3DStatus* output) const {
    if (!output || output->struct_size < 8) {
        return CD_ERROR_ARGUMENT;
    }
    const auto data = impl_->scene.snapshot();
    CdScene3DStatus result{};
    result.struct_size = std::min<uint32_t>(output->struct_size, sizeof(result));
    result.state = data.value("state").toInt();
    const auto number = [&](const char* key) {
        return data.value(key).toVariant().toULongLong();
    };
    result.frames = number("frames");
    result.epoch = number("epoch");
    result.gpu_bytes = number("gpuBytes") + number("hostGpuBytes");
    result.private_bytes = number("privateBytes");
    result.input_sequence = number("inputSequence");
    result.cpu_submit_ms = data.value("cpuMs").toDouble(-1);
    result.gpu_timestamp_ms = data.value("gpuMs").toDouble(-1);
    result.selected_node = data.value("selectedNode").toInt(-1);
    result.yaw = data.value("yaw").toDouble(.45);
    result.pitch = data.value("pitch").toDouble(.25);
    result.distance = data.value("distance").toDouble(4);
    const auto hit = data.value("hit").toArray();
    for (int i = 0; i < 3 && i < hit.size(); ++i) {
        result.hit_position[i] = hit[i].toDouble();
    }
    const auto clips = data.value("animations").toArray();
    result.animation_count = uint32_t(clips.size());
    const auto copy = [](char* target, size_t capacity, const QString& text) {
        const auto bytes = text.toUtf8();
        auto count = std::min(capacity - 1, size_t(bytes.size()));
        while (count && count < size_t(bytes.size()) && (uint8_t(bytes[qsizetype(count)]) & 0xC0) == 0x80) {
            --count;
        }
        std::memcpy(target, bytes.constData(), count);
    };
    copy(result.animations, sizeof(result.animations), data.value("animationLabels").toString("[]"));
    copy(result.message, sizeof(result.message), data.value("message").toString());
    std::memcpy(output, &result, result.struct_size);
    return CD_OK;
}

CdResult PreviewScene3D::input(const CdInput* event) {
    if (!event || event->struct_size < sizeof(*event) || event->kind > 6 || !std::isfinite(event->x) ||
        !std::isfinite(event->y) || !std::isfinite(event->wheel_delta)) {
        return CD_ERROR_ARGUMENT;
    }
    const auto rect = impl_->bounds;
    if (!impl_->active || !impl_->interactive || rect.width <= 0 || rect.height <= 0) {
        return CD_ERROR_UNSUPPORTED;
    }
    impl_->scene.input({{"kind", int(event->kind)},
                        {"buttons", int(event->buttons)},
                        {"x", (event->x - rect.x) / rect.width},
                        {"y", (event->y - rect.y) / rect.height},
                        {"wheel", event->wheel_delta},
                        {"inputSequence", QString::number(++impl_->inputSequence)}});
    return CD_OK;
}

bool PreviewScene3D::active() const {
    return impl_->active;
}

bool PreviewScene3D::captureReady() const {
    const auto status = impl_->scene.snapshot();
    return !impl_->active || (impl_->scene.state() == CD_SCENE3D_READY && !impl_->retained.isNull() &&
                              impl_->capturedEpoch == status.value("epoch").toVariant().toULongLong());
}

CdRect PreviewScene3D::bounds() const {
    return impl_->bounds;
}

void PreviewScene3D::pause(bool paused) {
    impl_->scene.setPaused(paused);
    if (paused) {
        impl_->staging.Reset();
        impl_->retained = {};
        impl_->pending = false;
    }
}

void PreviewScene3D::tick() {
    impl_->events.pump();
    if (impl_->pending) {
        impl_->changed();
    }
}

bool PreviewScene3D::render(const CdFrame& frame) {
    if (!impl_->active || !frame.rgba || !frame.width || !frame.height || frame.width > 4096 || frame.height > 4096 ||
        frame.stride < frame.width * 4 || frame.capacity < uint64_t(frame.stride) * frame.height) {
        return false;
    }
    if (!impl_->device) {
        const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL actual;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     levels, 1, D3D11_SDK_VERSION, &impl_->device, &actual, &impl_->context))) {
            return false;
        }
    }
    const QSize size(frame.width, frame.height);
    if (size != impl_->size) {
        impl_->staging.Reset();
        impl_->retained = {};
        impl_->pending = false;
        impl_->size = size;
    }
    bool changed = false;
    // Keep the worker and staging texture within the scene budget even on wide high-DPI previews.
    const QSize target = size.boundedTo(QSize(2048, 2048));
    const QSize surface = target == size ? size : size.scaled(target, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    auto* view = impl_->scene.texture(impl_->device.Get(), impl_->context.Get(), surface, &changed);
    if (impl_->pending) {
        D3D11_MAPPED_SUBRESOURCE map{};
        const auto result =
            impl_->context->Map(impl_->staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map);
        if (result == S_OK) {
            QImage image(static_cast<const uchar*>(map.pData), surface.width(), surface.height(), map.RowPitch,
                         QImage::Format_ARGB32_Premultiplied);
            impl_->retained = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            impl_->capturedEpoch = impl_->pendingEpoch;
            impl_->context->Unmap(impl_->staging.Get(), 0);
            impl_->pending = false;
            if (surface != size) {
                impl_->retained = impl_->retained.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
        } else if (result != DXGI_ERROR_WAS_STILL_DRAWING) {
            impl_->pending = false;
            return false;
        }
    }
    if (view && changed && !impl_->pending) {
        ComPtr<ID3D11Resource> resource;
        view->GetResource(&resource);
        if (!impl_->staging) {
            D3D11_TEXTURE2D_DESC description{};
            description.Width = surface.width();
            description.Height = surface.height();
            description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
            description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            description.Usage = D3D11_USAGE_STAGING;
            description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(impl_->device->CreateTexture2D(&description, nullptr, &impl_->staging))) {
                return false;
            }
        }
        impl_->context->CopyResource(impl_->staging.Get(), resource.Get());
        impl_->context->Flush();
        impl_->pending = true;
        impl_->pendingEpoch = impl_->scene.snapshot().value("epoch").toVariant().toULongLong();
        impl_->changed();
    }
    if (impl_->retained.isNull()) {
        return false;
    }
    for (uint32_t row = 0; row < frame.height; ++row) {
        std::memcpy(frame.rgba + uint64_t(row) * frame.stride, impl_->retained.constScanLine(row), frame.width * 4);
    }
    return true;
}
}  // namespace cdsdk
