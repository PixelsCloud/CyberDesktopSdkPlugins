#include "runtime/scene3d/PipelineCache.h"

#include <DiligentCore/Graphics/GraphicsEngine/interface/PipelineState.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Shader.h>
#include <DiligentCore/Graphics/GraphicsTools/interface/RenderStateCache.h>

#include <DiligentCore/Common/interface/DataBlobImpl.hpp>
#include <DiligentCore/Common/interface/ObjectBase.hpp>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QString>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cd::scene3d {
namespace {
using namespace Diligent;
constexpr Uint32 kVersion = 1;
constexpr qint64 kMaxCacheBytes = 16ll * 1024 * 1024;

// The upstream glTF renderer does not expose an MSAA count. Decorate its
// supported cache interface so its actual PSOs match the offscreen targets.
class CacheAdapter final : public ObjectBase<IRenderStateCache> {
public:
    CacheAdapter(IReferenceCounters* references, IRenderDevice* device);
    IMPLEMENT_QUERY_INTERFACE_IN_PLACE(IID_RenderStateCache, ObjectBase)
    bool DILIGENT_CALL_TYPE Load(const IDataBlob* data, Uint32 version, bool copy) override;
    bool DILIGENT_CALL_TYPE CreateShader(const ShaderCreateInfo& info, IShader** output) override;
    bool DILIGENT_CALL_TYPE CreateGraphicsPipelineState(const GraphicsPipelineStateCreateInfo& info,
                                                        IPipelineState** output) override;
    bool DILIGENT_CALL_TYPE CreateComputePipelineState(const ComputePipelineStateCreateInfo& info,
                                                       IPipelineState** output) override;
    bool DILIGENT_CALL_TYPE CreateRayTracingPipelineState(const RayTracingPipelineStateCreateInfo& info,
                                                          IPipelineState** output) override;
    bool DILIGENT_CALL_TYPE CreateTilePipelineState(const TilePipelineStateCreateInfo& info,
                                                    IPipelineState** output) override;
    Bool DILIGENT_CALL_TYPE WriteToBlob(Uint32 version, IDataBlob** output) override;
    Bool DILIGENT_CALL_TYPE WriteToStream(Uint32 version, IFileStream* stream) override;
    void DILIGENT_CALL_TYPE Reset() override;
    Uint32 DILIGENT_CALL_TYPE Reload(ReloadGraphicsPipelineCallbackType callback, void* data) override;
    Uint32 DILIGENT_CALL_TYPE GetContentVersion() const override;

private:
    RefCntAutoPtr<IRenderStateCache> cache_;
};

CacheAdapter::CacheAdapter(IReferenceCounters* references, IRenderDevice* device) : ObjectBase(references) {
    RenderStateCacheCreateInfo info;
    info.pDevice = device;
    info.LogLevel = RENDER_STATE_CACHE_LOG_LEVEL_DISABLED;
    CreateRenderStateCache(info, &cache_);
    if (!cache_) {
        throw std::runtime_error("Cannot initialize the Scene3D pipeline cache");
    }
}

bool CacheAdapter::Load(const IDataBlob* data, Uint32 version, bool copy) {
    return cache_->Load(data, version, copy);
}

bool CacheAdapter::CreateShader(const ShaderCreateInfo& info, IShader** output) {
    auto actual = info;
    actual.ShaderCompiler = SHADER_COMPILER_FXC;
    actual.HLSLVersion = {5, 0};
    // v2.5.6 GLTF_PBR_Renderer drops ENABLE_SHADOWS from material PSO flags.
    // Restore it through the supported shader-cache boundary only when this
    // renderer actually declares shadow maps; depth and IBL shaders stay intact.
    std::vector<ShaderMacro> macros;
    bool shadowMaps = false;
    for (Uint32 i = 0; i < actual.Macros.Count; ++i) {
        const auto& macro = actual.Macros.Elements[i];
        shadowMaps |= std::strcmp(macro.Name, "PBR_MAX_SHADOW_MAPS") == 0 && std::atoi(macro.Definition) > 0;
        macros.push_back(macro);
    }
    if (shadowMaps) {
        for (auto& macro : macros) {
            if (std::strcmp(macro.Name, "ENABLE_SHADOWS") == 0) {
                macro.Definition = "1";
            }
        }
        actual.Macros = {macros.data(), static_cast<Uint32>(macros.size())};
    }
    return cache_->CreateShader(actual, output);
}

bool CacheAdapter::CreateGraphicsPipelineState(const GraphicsPipelineStateCreateInfo& info, IPipelineState** output) {
    auto actual = info;
    if (actual.GraphicsPipeline.NumRenderTargets == 1 &&
        actual.GraphicsPipeline.RTVFormats[0] == TEX_FORMAT_BGRA8_UNORM &&
        actual.GraphicsPipeline.DSVFormat == TEX_FORMAT_D32_FLOAT) {
        actual.GraphicsPipeline.SmplDesc.Count = 4;
    }
    return cache_->CreateGraphicsPipelineState(actual, output);
}

bool CacheAdapter::CreateComputePipelineState(const ComputePipelineStateCreateInfo& info, IPipelineState** output) {
    return cache_->CreateComputePipelineState(info, output);
}

bool CacheAdapter::CreateRayTracingPipelineState(const RayTracingPipelineStateCreateInfo& info,
                                                 IPipelineState** output) {
    return cache_->CreateRayTracingPipelineState(info, output);
}

bool CacheAdapter::CreateTilePipelineState(const TilePipelineStateCreateInfo& info, IPipelineState** output) {
    return cache_->CreateTilePipelineState(info, output);
}

Bool CacheAdapter::WriteToBlob(Uint32 version, IDataBlob** output) {
    return cache_->WriteToBlob(version, output);
}

Bool CacheAdapter::WriteToStream(Uint32 version, IFileStream* stream) {
    return cache_->WriteToStream(version, stream);
}

void CacheAdapter::Reset() {
    cache_->Reset();
}

Uint32 CacheAdapter::Reload(ReloadGraphicsPipelineCallbackType callback, void* data) {
    return cache_->Reload(callback, data);
}

Uint32 CacheAdapter::GetContentVersion() const {
    return cache_->GetContentVersion();
}

}  // namespace

struct PipelineCache::Impl {
    QString path;
    RefCntAutoPtr<CacheAdapter> cache;
};

PipelineCache::PipelineCache(IRenderDevice* device, const QString& path) : impl_(std::make_unique<Impl>()) {
    impl_->path = path;
    impl_->cache = MakeNewRCObj<CacheAdapter>()(device);
    QFile file(path);
    if (!path.isEmpty() && file.size() > 40 && file.size() <= kMaxCacheBytes + 40 && file.open(QIODevice::ReadOnly)) {
        const auto bytes = file.readAll();
        const auto payload = bytes.sliced(40);
        if (bytes.first(8) == QByteArray("CD3DC01\0", 8) &&
            bytes.sliced(8, 32) == QCryptographicHash::hash(payload, QCryptographicHash::Sha256)) {
            auto blob = DataBlobImpl::Create(payload.size(), payload.constData());
            if (!impl_->cache->Load(blob, kVersion, true)) {
                impl_->cache->Reset();
            }
        }
    }
}

PipelineCache::~PipelineCache() = default;

IRenderStateCache* PipelineCache::get() const {
    return impl_->cache;
}

void PipelineCache::save() {
    if (impl_->path.isEmpty()) {
        return;
    }
    const QDir directory(QFileInfo(impl_->path).absolutePath());
    if (!QDir().mkpath(directory.absolutePath())) {
        return;
    }
    QLockFile lock(directory.filePath("scene3d-cache.lock"));
    if (!lock.tryLock(0)) {
        return;
    }
    // Never evict another instance's live cache. Stop admitting disk cache
    // growth at the directory budget; GPU compilation remains available.
    qint64 diskBytes = 0;
    const auto files = directory.entryInfoList({"*.bin"}, QDir::Files);
    for (const auto& entry : files) {
        diskBytes += entry.size();
    }
    if (files.size() >= 128 || diskBytes + kMaxCacheBytes > (128ll << 20)) {
        return;
    }
    RefCntAutoPtr<IDataBlob> blob;
    if (!impl_->cache->WriteToBlob(kVersion, &blob) || !blob || blob->GetSize() > kMaxCacheBytes ||
        !QDir().mkpath(QFileInfo(impl_->path).absolutePath())) {
        return;
    }
    QSaveFile file(impl_->path);
    const QByteArray payload(static_cast<const char*>(blob->GetConstDataPtr()), blob->GetSize());
    const auto header = QByteArray("CD3DC01\0", 8) + QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    if (file.open(QIODevice::WriteOnly) && file.write(header) == header.size() &&
        file.write(payload) == payload.size()) {
        file.commit();
    }
}

}  // namespace cd::scene3d
