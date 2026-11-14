#include "runtime/scene3d/ImportDevice.h"

#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>

#include <DiligentCore/Common/interface/ObjectBase.hpp>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>

namespace cd::scene3d {
namespace {
using namespace Diligent;

class ImportDevice final : public ObjectBase<IRenderDevice> {
public:
    ImportDevice(IReferenceCounters* references, IRenderDevice* device);
    IMPLEMENT_QUERY_INTERFACE_IN_PLACE(IID_RenderDevice, ObjectBase)
    void DILIGENT_CALL_TYPE CreateBuffer(const BufferDesc& description, const BufferData* data,
                                         IBuffer** output) override;

    // Forward the mature device's remaining API at this temporary import boundary.
#define CD_IMPORT_FORWARD2(name, type, result)                                 \
    void DILIGENT_CALL_TYPE name(const type& info, result** output) override { \
        device_->name(info, output);                                           \
    }
    CD_IMPORT_FORWARD2(CreateSampler, SamplerDesc, ISampler)
    CD_IMPORT_FORWARD2(CreateResourceMapping, ResourceMappingCreateInfo, IResourceMapping)
    CD_IMPORT_FORWARD2(CreateGraphicsPipelineState, GraphicsPipelineStateCreateInfo, IPipelineState)
    CD_IMPORT_FORWARD2(CreateComputePipelineState, ComputePipelineStateCreateInfo, IPipelineState)
    CD_IMPORT_FORWARD2(CreateRayTracingPipelineState, RayTracingPipelineStateCreateInfo, IPipelineState)
    CD_IMPORT_FORWARD2(CreateTilePipelineState, TilePipelineStateCreateInfo, IPipelineState)
    CD_IMPORT_FORWARD2(CreateFence, FenceDesc, IFence)
    CD_IMPORT_FORWARD2(CreateQuery, QueryDesc, IQuery)
    CD_IMPORT_FORWARD2(CreateRenderPass, RenderPassDesc, IRenderPass)
    CD_IMPORT_FORWARD2(CreateFramebuffer, FramebufferDesc, IFramebuffer)
    CD_IMPORT_FORWARD2(CreateBLAS, BottomLevelASDesc, IBottomLevelAS)
    CD_IMPORT_FORWARD2(CreateTLAS, TopLevelASDesc, ITopLevelAS)
    CD_IMPORT_FORWARD2(CreateSBT, ShaderBindingTableDesc, IShaderBindingTable)
    CD_IMPORT_FORWARD2(CreatePipelineResourceSignature, PipelineResourceSignatureDesc, IPipelineResourceSignature)
    CD_IMPORT_FORWARD2(CreateDeviceMemory, DeviceMemoryCreateInfo, IDeviceMemory)
    CD_IMPORT_FORWARD2(CreatePipelineStateCache, PipelineStateCacheCreateInfo, IPipelineStateCache)
#undef CD_IMPORT_FORWARD2

    void DILIGENT_CALL_TYPE CreateTexture(const TextureDesc& description, const TextureData* data,
                                          ITexture** output) override;
    void DILIGENT_CALL_TYPE CreateShader(const ShaderCreateInfo& info, IShader** output, IDataBlob** errors) override;
    const RenderDeviceInfo& DILIGENT_CALL_TYPE GetDeviceInfo() const override;
    const GraphicsAdapterInfo& DILIGENT_CALL_TYPE GetAdapterInfo() const override;
    const TextureFormatInfo& DILIGENT_CALL_TYPE GetTextureFormatInfo(TEXTURE_FORMAT format) const override;
    const TextureFormatInfoExt& DILIGENT_CALL_TYPE GetTextureFormatInfoExt(TEXTURE_FORMAT format) override;
    SparseTextureFormatInfo DILIGENT_CALL_TYPE GetSparseTextureFormatInfo(TEXTURE_FORMAT format,
                                                                          RESOURCE_DIMENSION dimension,
                                                                          Uint32 samples) const override;
    void DILIGENT_CALL_TYPE ReleaseStaleResources(Bool force) override;
    void DILIGENT_CALL_TYPE IdleGPU() override;
    IEngineFactory* DILIGENT_CALL_TYPE GetEngineFactory() const override;
    IThreadPool* DILIGENT_CALL_TYPE GetShaderCompilationThreadPool() const override;

private:
    RefCntAutoPtr<IRenderDevice> device_;
};

ImportDevice::ImportDevice(IReferenceCounters* references, IRenderDevice* device)
    : ObjectBase(references), device_(device) {}

void ImportDevice::CreateBuffer(const BufferDesc& description, const BufferData* data, IBuffer** output) {
    auto actual = description;
    if ((actual.BindFlags & BIND_VERTEX_BUFFER) && (actual.BindFlags & BIND_UNORDERED_ACCESS)) {
        actual.Usage = USAGE_DEFAULT;
        actual.Mode = BUFFER_MODE_RAW;
        actual.ElementByteStride = 0;
    }
    device_->CreateBuffer(actual, data, output);
}

void ImportDevice::CreateTexture(const TextureDesc& description, const TextureData* data, ITexture** output) {
    device_->CreateTexture(description, data, output);
}

void ImportDevice::CreateShader(const ShaderCreateInfo& info, IShader** output, IDataBlob** errors) {
    device_->CreateShader(info, output, errors);
}

const RenderDeviceInfo& ImportDevice::GetDeviceInfo() const {
    return device_->GetDeviceInfo();
}

const GraphicsAdapterInfo& ImportDevice::GetAdapterInfo() const {
    return device_->GetAdapterInfo();
}

const TextureFormatInfo& ImportDevice::GetTextureFormatInfo(TEXTURE_FORMAT format) const {
    return device_->GetTextureFormatInfo(format);
}

const TextureFormatInfoExt& ImportDevice::GetTextureFormatInfoExt(TEXTURE_FORMAT format) {
    return device_->GetTextureFormatInfoExt(format);
}

SparseTextureFormatInfo ImportDevice::GetSparseTextureFormatInfo(TEXTURE_FORMAT format, RESOURCE_DIMENSION dimension,
                                                                 Uint32 samples) const {
    return device_->GetSparseTextureFormatInfo(format, dimension, samples);
}

void ImportDevice::ReleaseStaleResources(Bool force) {
    device_->ReleaseStaleResources(force);
}

void ImportDevice::IdleGPU() {
    device_->IdleGPU();
}

IEngineFactory* ImportDevice::GetEngineFactory() const {
    return device_->GetEngineFactory();
}

IThreadPool* ImportDevice::GetShaderCompilationThreadPool() const {
    return device_->GetShaderCompilationThreadPool();
}
}  // namespace

void createMorphImportDevice(Diligent::IRenderDevice* device, Diligent::IRenderDevice** output) {
    RefCntAutoPtr<ImportDevice> adapter{MakeNewRCObj<ImportDevice>()(device)};
    *output = adapter.Detach();
}
}  // namespace cd::scene3d
