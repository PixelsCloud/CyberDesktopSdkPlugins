#include "runtime/scene3d/probe/Renderer.h"

// Diligent's native texture header borrows ID3D11Resource without declaring it.
// clang-format off
#include <d3d11.h>
// clang-format on

#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/PipelineState.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Shader.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceBinding.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceVariable.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngineD3D11/interface/EngineFactoryD3D11.h>
#include <DiligentCore/Graphics/GraphicsEngineD3D11/interface/TextureD3D11.h>
#include <DirectXMath.h>
#include <d3d11sdklayers.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <array>
#include <stdexcept>
#include <thread>

namespace cd::scene3d::probe {
namespace {

using Microsoft::WRL::ComPtr;
using namespace Diligent;
using namespace DirectX;
constexpr std::uint32_t kSamples = 4;
constexpr std::uint32_t kShadowEdge = 1024;

struct Vertex {
    float position[3];
    float normal[3];
};

constexpr std::array<Vertex, 24> kVertices{{
    {{-1, -1, 1}, {0, 0, 1}},   {{1, -1, 1}, {0, 0, 1}},    {{1, 1, 1}, {0, 0, 1}},    {{-1, 1, 1}, {0, 0, 1}},
    {{1, -1, -1}, {0, 0, -1}},  {{-1, -1, -1}, {0, 0, -1}}, {{-1, 1, -1}, {0, 0, -1}}, {{1, 1, -1}, {0, 0, -1}},
    {{1, -1, 1}, {1, 0, 0}},    {{1, -1, -1}, {1, 0, 0}},   {{1, 1, -1}, {1, 0, 0}},   {{1, 1, 1}, {1, 0, 0}},
    {{-1, -1, -1}, {-1, 0, 0}}, {{-1, -1, 1}, {-1, 0, 0}},  {{-1, 1, 1}, {-1, 0, 0}},  {{-1, 1, -1}, {-1, 0, 0}},
    {{-1, 1, 1}, {0, 1, 0}},    {{1, 1, 1}, {0, 1, 0}},     {{1, 1, -1}, {0, 1, 0}},   {{-1, 1, -1}, {0, 1, 0}},
    {{-1, -1, -1}, {0, -1, 0}}, {{1, -1, -1}, {0, -1, 0}},  {{1, -1, 1}, {0, -1, 0}},  {{-1, -1, 1}, {0, -1, 0}},
}};

constexpr std::array<std::uint16_t, 36> kIndices{{
    0,  1,  2,  0,  2,  3,  4,  5,  6,  4,  6,  7,  8,  9,  10, 8,  10, 11,
    12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23,
}};

struct alignas(16) Constants {
    XMFLOAT4X4 world;
    XMFLOAT4X4 viewProjection;
    XMFLOAT4X4 lightViewProjection;
    XMFLOAT4 color;
    XMFLOAT4 options;
};

constexpr char kShader[] = R"hlsl(
cbuffer Constants {
    float4x4 world;
    float4x4 viewProjection;
    float4x4 lightViewProjection;
    float4 baseColor;
    float4 options;
};
Texture2D<float> shadowMap;
SamplerComparisonState shadowMap_sampler;
struct VertexOutput {
    float4 position : SV_POSITION;
    float3 normal : NORMAL;
    float4 lightPosition : TEXCOORD0;
};
float4 shadowMain(float3 position : ATTRIB0) : SV_POSITION {
    return mul(lightViewProjection, mul(world, float4(position, 1)));
}
VertexOutput vsMain(float3 position : ATTRIB0, float3 normal : ATTRIB1) {
    VertexOutput output;
    output.position = mul(viewProjection, mul(world, float4(position, 1)));
    output.normal = mul((float3x3)world, normal);
    output.lightPosition = mul(lightViewProjection, mul(world, float4(position, 1)));
    return output;
}
float3 encodeSrgb(float3 linearColor) {
    return lerp(12.92 * linearColor, 1.055 * pow(max(linearColor, 0), 1.0 / 2.4) - 0.055,
                step(0.0031308, linearColor));
}
float4 psMain(VertexOutput input) : SV_TARGET {
    float3 normal = normalize(input.normal);
    float diffuse = max(0, dot(normal, normalize(float3(-0.5, 0.8, 0.9))));
    float3 light = input.lightPosition.xyz / input.lightPosition.w;
    float2 uv = float2(light.x * 0.5 + 0.5, 0.5 - light.y * 0.5);
    float visibility = 1;
    if (options.x > 0.5 && all(uv >= 0) && all(uv <= 1) && light.z > 0 && light.z < 1) {
        visibility = shadowMap.SampleCmpLevelZero(shadowMap_sampler, uv, light.z - 0.0015);
    }
    float3 linearColor = baseColor.rgb * (0.18 + 0.72 * diffuse * visibility);
    return float4(encodeSrgb(linearColor), 1);
}
)hlsl";

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

}  // namespace

struct Renderer::Impl {
    std::thread::id owner = std::this_thread::get_id();
    std::uint32_t edge = 0;
    AdapterInfo adapterInfo;
    ComPtr<ID3D11Device> nativeDevice;
    ComPtr<ID3D11DeviceContext> nativeContext;
    RefCntAutoPtr<IRenderDevice> renderDevice;
    RefCntAutoPtr<IDeviceContext> renderContext;
    RefCntAutoPtr<ITexture> color;
    RefCntAutoPtr<ITexture> depth;
    RefCntAutoPtr<ITexture> resolved;
    RefCntAutoPtr<ITexture> shadow;
    ComPtr<ID3D11Texture2D> nativeOutput;
    RefCntAutoPtr<IBuffer> vertices;
    RefCntAutoPtr<IBuffer> indices;
    RefCntAutoPtr<IBuffer> constants;
    std::array<RefCntAutoPtr<IPipelineState>, 2> pipelines;
    std::array<RefCntAutoPtr<IShaderResourceBinding>, 2> bindings;
    RefCntAutoPtr<IPipelineState> shadowPipeline;
    RefCntAutoPtr<IShaderResourceBinding> shadowBinding;

    explicit Impl(std::uint32_t size);
    ~Impl();
    void createDevice();
    void createTargets();
    void createPipeline();
    void draw(float angle, bool reverseOrder, bool depthEnabled, bool shadowsEnabled);
    void drawObjects(float angle, bool reverseOrder, bool shadowsEnabled);
};

Renderer::Impl::Impl(std::uint32_t size) : edge(size) {
    require(size >= 64 && size <= 2048, "Probe edge must be in [64, 2048]");
    createDevice();
    createTargets();
    createPipeline();
}

Renderer::Impl::~Impl() {
    // No idle wait: references and queued work belong to this isolated device.
    if (renderContext) {
        renderContext->Flush();
    }
}

void Renderer::Impl::createDevice() {
    ComPtr<IDXGIFactory1> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))), "CreateDXGIFactory1 failed");
    constexpr D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT result = factory->EnumAdapters1(index, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        require(SUCCEEDED(result), "Adapter enumeration failed");
        DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)), "Adapter description failed");
        if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            continue;
        }

        D3D_FEATURE_LEVEL obtained{};
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_DEBUG;
        HRESULT created = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels, 1,
                                            D3D11_SDK_VERSION, &nativeDevice, &obtained, &nativeContext);
        if (created == DXGI_ERROR_SDK_COMPONENT_MISSING) {
            flags &= ~D3D11_CREATE_DEVICE_DEBUG;
            created = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels, 1,
                                        D3D11_SDK_VERSION, &nativeDevice, &obtained, &nativeContext);
        }
        if (FAILED(created)) {
            continue;
        }
        adapterInfo = {description.Description, description.AdapterLuid.LowPart, description.AdapterLuid.HighPart,
                       static_cast<std::uint32_t>(obtained), (flags & D3D11_CREATE_DEVICE_DEBUG) != 0};
        break;
    }
    require(nativeDevice != nullptr, "No hardware D3D11 FL11_0 device; software fallback is disabled");
    if (adapterInfo.debugLayer) {
        ComPtr<ID3D11InfoQueue> queue;
        require(SUCCEEDED(nativeDevice.As(&queue)) && SUCCEEDED(queue->SetMessageCountLimit(256)),
                "Could not bound the debug message queue");
    }
    for (const auto format : {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_D32_FLOAT}) {
        UINT quality = 0;
        require(SUCCEEDED(nativeDevice->CheckMultisampleQualityLevels(format, kSamples, &quality)) && quality > 0,
                "The hardware does not support required 4x MSAA color/depth");
    }

    EngineD3D11CreateInfo info;
    info.SetValidationLevel(VALIDATION_LEVEL_2);
    GetEngineFactoryD3D11()->AttachToD3D11Device(nativeDevice.Get(), nativeContext.Get(), info, &renderDevice,
                                                 &renderContext);
    require(renderDevice && renderContext, "Diligent could not attach to hardware device");
}

void Renderer::Impl::createTargets() {
    TextureDesc description;
    description.Name = "Scene3D probe MSAA color";
    description.Type = RESOURCE_DIM_TEX_2D;
    description.Width = edge;
    description.Height = edge;
    description.Format = TEX_FORMAT_BGRA8_UNORM;
    description.SampleCount = kSamples;
    description.BindFlags = BIND_RENDER_TARGET;
    renderDevice->CreateTexture(description, nullptr, &color);
    require(color != nullptr, "Color target allocation failed");

    description.Name = "Scene3D probe MSAA depth";
    description.Format = TEX_FORMAT_D32_FLOAT;
    description.BindFlags = BIND_DEPTH_STENCIL;
    renderDevice->CreateTexture(description, nullptr, &depth);
    require(depth != nullptr, "Depth target allocation failed");

    description.Name = "Scene3D probe premultiplied output";
    description.Format = TEX_FORMAT_BGRA8_UNORM;
    description.SampleCount = 1;
    description.BindFlags = BIND_SHADER_RESOURCE | BIND_RENDER_TARGET;
    renderDevice->CreateTexture(description, nullptr, &resolved);
    require(resolved != nullptr, "Resolve target allocation failed");
    RefCntAutoPtr<ITextureD3D11> nativeTexture(resolved, IID_TextureD3D11);
    require(nativeTexture != nullptr, "Output has no D3D11 texture interface");
    require(SUCCEEDED(nativeTexture->GetD3D11Texture()->QueryInterface(IID_PPV_ARGS(&nativeOutput))),
            "Output is not a native D3D11 texture2D");

    description.Name = "Scene3D probe directional shadow";
    description.Width = kShadowEdge;
    description.Height = kShadowEdge;
    description.Format = TEX_FORMAT_D32_FLOAT;
    description.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
    renderDevice->CreateTexture(description, nullptr, &shadow);
    require(shadow != nullptr, "Shadow target allocation failed");
}

void Renderer::Impl::createPipeline() {
    BufferDesc buffer;
    buffer.Name = "Scene3D probe cube vertices";
    buffer.Size = sizeof(kVertices);
    buffer.Usage = USAGE_IMMUTABLE;
    buffer.BindFlags = BIND_VERTEX_BUFFER;
    BufferData data{kVertices.data(), sizeof(kVertices)};
    renderDevice->CreateBuffer(buffer, &data, &vertices);
    buffer.Name = "Scene3D probe cube indices";
    buffer.Size = sizeof(kIndices);
    buffer.BindFlags = BIND_INDEX_BUFFER;
    data = BufferData{kIndices.data(), sizeof(kIndices)};
    renderDevice->CreateBuffer(buffer, &data, &indices);
    buffer.Name = "Scene3D probe constants";
    buffer.Size = sizeof(Constants);
    buffer.Usage = USAGE_DEFAULT;
    buffer.BindFlags = BIND_UNIFORM_BUFFER;
    renderDevice->CreateBuffer(buffer, nullptr, &constants);
    require(vertices && indices && constants, "Mesh/constant buffer allocation failed");

    ShaderCreateInfo shader;
    shader.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    shader.Desc.UseCombinedTextureSamplers = true;
    shader.ShaderCompiler = SHADER_COMPILER_FXC;
    shader.HLSLVersion = {5, 0};
    shader.Source = kShader;
    shader.Desc.Name = "Scene3D probe vertex shader";
    shader.Desc.ShaderType = SHADER_TYPE_VERTEX;
    shader.EntryPoint = "vsMain";
    RefCntAutoPtr<IShader> vertexShader;
    renderDevice->CreateShader(shader, &vertexShader);
    shader.Desc.Name = "Scene3D probe pixel shader";
    shader.Desc.ShaderType = SHADER_TYPE_PIXEL;
    shader.EntryPoint = "psMain";
    RefCntAutoPtr<IShader> pixelShader;
    renderDevice->CreateShader(shader, &pixelShader);
    require(vertexShader && pixelShader, "Fixture shader compilation failed");

    const LayoutElement layout[] = {{0, 0, 3, VT_FLOAT32, false}, {1, 0, 3, VT_FLOAT32, false}};
    SamplerDesc sampler;
    sampler.MinFilter = FILTER_TYPE_COMPARISON_LINEAR;
    sampler.MagFilter = FILTER_TYPE_COMPARISON_LINEAR;
    sampler.MipFilter = FILTER_TYPE_COMPARISON_LINEAR;
    sampler.AddressU = TEXTURE_ADDRESS_CLAMP;
    sampler.AddressV = TEXTURE_ADDRESS_CLAMP;
    sampler.ComparisonFunc = COMPARISON_FUNC_LESS_EQUAL;
    const ImmutableSamplerDesc immutableSampler{SHADER_TYPE_PIXEL, "shadowMap", sampler};
    for (std::size_t index = 0; index < pipelines.size(); ++index) {
        GraphicsPipelineStateCreateInfo pipeline;
        pipeline.PSODesc.Name = index == 0 ? "Scene3D depth test enabled" : "Scene3D depth test control";
        pipeline.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
        pipeline.PSODesc.ResourceLayout.ImmutableSamplers = &immutableSampler;
        pipeline.PSODesc.ResourceLayout.NumImmutableSamplers = 1;
        pipeline.pVS = vertexShader;
        pipeline.pPS = pixelShader;
        auto& graphics = pipeline.GraphicsPipeline;
        graphics.NumRenderTargets = 1;
        graphics.RTVFormats[0] = TEX_FORMAT_BGRA8_UNORM;
        graphics.DSVFormat = TEX_FORMAT_D32_FLOAT;
        graphics.SmplDesc.Count = kSamples;
        graphics.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        graphics.RasterizerDesc.CullMode = CULL_MODE_NONE;
        graphics.DepthStencilDesc.DepthEnable = index == 0;
        graphics.DepthStencilDesc.DepthWriteEnable = index == 0;
        graphics.InputLayout.LayoutElements = layout;
        graphics.InputLayout.NumElements = static_cast<Uint32>(std::size(layout));
        renderDevice->CreateGraphicsPipelineState(pipeline, &pipelines[index]);
        require(pipelines[index] != nullptr, "Graphics pipeline creation failed");
        for (const auto stage : {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL}) {
            auto* variable = pipelines[index]->GetStaticVariableByName(stage, "Constants");
            require(variable != nullptr, "Shader constants were not reflected");
            variable->Set(constants);
        }
        auto* shadowVariable = pipelines[index]->GetStaticVariableByName(SHADER_TYPE_PIXEL, "shadowMap");
        require(shadowVariable != nullptr, "Shadow map was not reflected");
        shadowVariable->Set(shadow->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        pipelines[index]->CreateShaderResourceBinding(&bindings[index], true);
        require(bindings[index] != nullptr, "Shader resource binding creation failed");
    }

    shader.Desc.Name = "Scene3D probe shadow vertex shader";
    shader.Desc.ShaderType = SHADER_TYPE_VERTEX;
    shader.EntryPoint = "shadowMain";
    RefCntAutoPtr<IShader> shadowShader;
    renderDevice->CreateShader(shader, &shadowShader);
    require(shadowShader != nullptr, "Shadow vertex shader compilation failed");
    GraphicsPipelineStateCreateInfo shadowInfo;
    shadowInfo.PSODesc.Name = "Scene3D directional shadow depth pass";
    shadowInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    shadowInfo.pVS = shadowShader;
    shadowInfo.GraphicsPipeline.NumRenderTargets = 0;
    shadowInfo.GraphicsPipeline.DSVFormat = TEX_FORMAT_D32_FLOAT;
    shadowInfo.GraphicsPipeline.RasterizerDesc.CullMode = CULL_MODE_NONE;
    LayoutElement position{0, 0, 3, VT_FLOAT32, false};
    position.Stride = sizeof(Vertex);
    shadowInfo.GraphicsPipeline.InputLayout.LayoutElements = &position;
    shadowInfo.GraphicsPipeline.InputLayout.NumElements = 1;
    renderDevice->CreateGraphicsPipelineState(shadowInfo, &shadowPipeline);
    require(shadowPipeline != nullptr, "Shadow pipeline creation failed");
    auto* variable = shadowPipeline->GetStaticVariableByName(SHADER_TYPE_VERTEX, "Constants");
    require(variable != nullptr, "Shadow constants were not reflected");
    variable->Set(constants);
    shadowPipeline->CreateShaderResourceBinding(&shadowBinding, true);
    require(shadowBinding != nullptr, "Shadow shader binding creation failed");
}

void Renderer::Impl::draw(float angle, bool reverseOrder, bool depthEnabled, bool shadowsEnabled) {
    require(owner == std::this_thread::get_id(), "Renderer used outside its owner thread");
    IBuffer* vertexBuffers[] = {vertices};
    const Uint64 offset = 0;
    renderContext->SetVertexBuffers(0, 1, vertexBuffers, &offset, RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                    SET_VERTEX_BUFFERS_FLAG_RESET);
    renderContext->SetIndexBuffer(indices, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    auto* shadowTarget = shadow->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
    renderContext->SetRenderTargets(0, nullptr, shadowTarget, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    renderContext->ClearDepthStencil(shadowTarget, CLEAR_DEPTH_FLAG, 1, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const Viewport shadowViewport{static_cast<float>(kShadowEdge), static_cast<float>(kShadowEdge)};
    renderContext->SetViewports(1, &shadowViewport, kShadowEdge, kShadowEdge);
    renderContext->SetPipelineState(shadowPipeline);
    renderContext->CommitShaderResources(shadowBinding, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    drawObjects(angle, reverseOrder, shadowsEnabled);

    auto* target = color->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    auto* depthTarget = depth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
    renderContext->SetRenderTargets(1, &target, depthTarget, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const float clear[] = {0, 0, 0, 0};
    renderContext->ClearRenderTarget(target, clear, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    renderContext->ClearDepthStencil(depthTarget, CLEAR_DEPTH_FLAG, 1, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const Viewport viewport{0.0f, 0.0f, static_cast<float>(edge), static_cast<float>(edge)};
    renderContext->SetViewports(1, &viewport, edge, edge);

    const std::size_t pipeline = depthEnabled ? 0 : 1;
    renderContext->SetPipelineState(pipelines[pipeline]);
    renderContext->CommitShaderResources(bindings[pipeline], RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    drawObjects(angle, reverseOrder, shadowsEnabled);

    renderContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
    ResolveTextureSubresourceAttribs resolve;
    resolve.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    resolve.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    renderContext->ResolveTextureSubresource(color, resolved, resolve);
    renderContext->Flush();
}

void Renderer::Impl::drawObjects(float angle, bool reverseOrder, bool shadowsEnabled) {
    const XMMATRIX view = XMMatrixLookAtRH(XMVectorSet(3, 2.6f, 5, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0));
    const XMMATRIX projection = XMMatrixPerspectiveFovRH(XM_PI / 3.0f, 1, 0.1f, 40);
    const XMMATRIX lightView =
        XMMatrixLookAtRH(XMVectorSet(-4, 6.4f, 7.2f, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0));
    const XMMATRIX lightProjection = XMMatrixOrthographicRH(5, 5, 0.1f, 30);
    for (int draw = 0; draw < 3; ++draw) {
        const int object = reverseOrder ? 2 - draw : draw;
        const float side = object == 0 ? -1.0f : 1.0f;
        const XMMATRIX world = object == 2
                                   ? XMMatrixScaling(1.9f, 0.04f, 1.6f) * XMMatrixTranslation(0, -1.1f, 0)
                                   : XMMatrixScaling(0.72f, 0.72f, 0.72f) *
                                         XMMatrixRotationRollPitchYaw(0.15f * side, angle * side, 0.12f * side) *
                                         XMMatrixTranslation(side * 0.42f, side * 0.15f, side * 0.2f);
        Constants values;
        // Rows of a DirectXMath row-vector matrix are the columns of the
        // equivalent shader column-vector matrix. Preserve that memory layout.
        XMStoreFloat4x4(&values.world, world);
        XMStoreFloat4x4(&values.viewProjection, view * projection);
        XMStoreFloat4x4(&values.lightViewProjection, lightView * lightProjection);
        values.color = object == 0 ? XMFLOAT4{0.08f, 0.58f, 0.52f, 1} : XMFLOAT4{0.95f, 0.28f, 0.06f, 1};
        if (object == 2) {
            values.color = {0.38f, 0.40f, 0.45f, 1};
        }
        values.options = {shadowsEnabled ? 1.0f : 0.0f, 0, 0, 0};
        renderContext->UpdateBuffer(constants, 0, sizeof(values), &values, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DrawIndexedAttribs attributes;
        attributes.NumIndices = static_cast<Uint32>(kIndices.size());
        attributes.IndexType = VT_UINT16;
        attributes.Flags = DRAW_FLAG_VERIFY_ALL;
        renderContext->DrawIndexed(attributes);
    }
}

Renderer::Renderer(std::uint32_t size) : impl_(std::make_unique<Impl>(size)) {}

Renderer::~Renderer() = default;

void Renderer::render(float angle, bool reverseOrder, bool depthEnabled, bool shadowsEnabled) {
    impl_->draw(angle, reverseOrder, depthEnabled, shadowsEnabled);
}

const AdapterInfo& Renderer::adapter() const {
    return impl_->adapterInfo;
}

std::uint32_t Renderer::size() const {
    return impl_->edge;
}

ID3D11Device* Renderer::device() const {
    return impl_->nativeDevice.Get();
}

ID3D11DeviceContext* Renderer::context() const {
    return impl_->nativeContext.Get();
}

ID3D11Texture2D* Renderer::output() const {
    return impl_->nativeOutput.Get();
}

}  // namespace cd::scene3d::probe
