#include "plugins/particle-fountains/GpuParticles.h"

#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/Native.h>
#include <CyberCanvas/ResourceAccount.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dxgi.h>
#include <sdk/services/GpuPass.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <vector>

#include "GpuParticles.ps.h"
#include "GpuParticles.vs.h"
#include "plugins/particle-fountains/Model.h"

namespace fountains {
namespace {
using cybercanvas::ComPtr;
using Clock = std::chrono::steady_clock;

void checked(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        throw std::system_error(int(result), std::system_category(), operation);
    }
}

uint64_t elapsed(Clock::time_point start) {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}
}  // namespace

struct GpuParticles::Impl {
    CdGpuPassApi api{};
    void* host = nullptr;
    cybercanvas::ResourceAccount account;
    ComPtr<IUnknown> lease;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> particles, constants, palette;
    ComPtr<ID3D11ShaderResourceView> colors, circles;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11SamplerState> sampler;
    uint32_t capacity = 0, atlasBucket = 0, atlasWidth = 0, atlasHeight = 0;
    uint64_t stamp = 0, paletteRevision = 0, retryAfter = 0;
    uintptr_t uploadedIdentity = 0;  // Address identity only, not an observer of snapshot storage.
    bool timings = false;
    GpuParticleStats counters;

    void reset() {
        particles.Reset();
        constants.Reset();
        palette.Reset();
        colors.Reset();
        circles.Reset();
        vertex.Reset();
        pixel.Reset();
        layout.Reset();
        blend.Reset();
        raster.Reset();
        sampler.Reset();
        device.Reset();
        lease.Reset();
        capacity = atlasBucket = atlasWidth = atlasHeight = 0;
        stamp = paletteRevision = 0;
        uploadedIdentity = 0;
        counters.residentBytes = 0;
    }

    void initialize(ID3D11Device& value, uint32_t count) {
        reset();
        if (value.GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) {
            throw std::runtime_error("GPU particles require feature level 11");
        }
        device = &value;
        const uint64_t bytes = uint64_t(count) * sizeof(Particle) + 32768 + sizeof(GpuParticleParameters);
        lease = account.acquire(bytes);
        checked(value.CreateVertexShader(kGpuParticlesVS, sizeof(kGpuParticlesVS), nullptr, &vertex), "particle VS");
        checked(value.CreatePixelShader(kGpuParticlesPS, sizeof(kGpuParticlesPS), nullptr, &pixel), "particle PS");
        const D3D11_INPUT_ELEMENT_DESC elements[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"RADIUS", 0, DXGI_FORMAT_R32_FLOAT, 0, 8, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"OPACITY", 0, DXGI_FORMAT_R32_FLOAT, 0, 12, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"SPECTRUM", 0, DXGI_FORMAT_R32_FLOAT, 0, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"ACCENT", 0, DXGI_FORMAT_R32_FLOAT, 0, 28, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"DELTA", 0, DXGI_FORMAT_R16G16_SINT, 0, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
        checked(value.CreateInputLayout(elements, UINT(std::size(elements)), kGpuParticlesVS, sizeof(kGpuParticlesVS),
                                        &layout),
                "particle input layout");
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth = count * sizeof(Particle);
        buffer.Usage = D3D11_USAGE_DYNAMIC;
        buffer.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        checked(value.CreateBuffer(&buffer, nullptr, &particles), "particle snapshot buffer");
        buffer.ByteWidth = sizeof(GpuParticleParameters);
        buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        checked(value.CreateBuffer(&buffer, nullptr, &constants), "particle constants");
        buffer.ByteWidth = 32768;
        buffer.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        checked(value.CreateBuffer(&buffer, nullptr, &palette), "particle palette");
        D3D11_SHADER_RESOURCE_VIEW_DESC resource{};
        resource.Format = DXGI_FORMAT_R32_UINT;
        resource.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        resource.Buffer.NumElements = 8192;
        checked(value.CreateShaderResourceView(palette.Get(), &resource, &colors), "particle palette view");
        D3D11_BLEND_DESC blending{};
        auto& target = blending.RenderTarget[0];
        target.BlendEnable = true;
        target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        checked(value.CreateBlendState(&blending, &blend), "particle blending");
        D3D11_RASTERIZER_DESC rasterizing{};
        rasterizing.FillMode = D3D11_FILL_SOLID;
        rasterizing.CullMode = D3D11_CULL_NONE;
        rasterizing.DepthClipEnable = true;
        checked(value.CreateRasterizerState(&rasterizing, &raster), "particle raster state");
        D3D11_SAMPLER_DESC sampling{};
        sampling.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.MaxLOD = D3D11_FLOAT32_MAX;
        checked(value.CreateSamplerState(&sampling, &sampler), "particle sampler");
        retain(particles.Get(), lease.Get());
        retain(constants.Get(), lease.Get());
        retain(palette.Get(), lease.Get());
        capacity = count;
        counters.residentBytes = bytes;
    }

    void createAtlas(ID3D11Device& value, uint32_t bucket) {
        // A DPI change affects only the circle mask. Keep the uploaded snapshot,
        // shader state and palette, and charge the texture for its own lifetime.
        circles.Reset();
        atlasWidth = 0;
        for (uint32_t size = 8; size <= bucket; size *= 2) {
            atlasWidth += size + 2;
        }
        atlasHeight = bucket + 2;
        const auto bytes = uint64_t(atlasWidth) * atlasHeight * 4;
        const auto textureLease = account.acquire(bytes);
        // A tiny, one-time software atlas avoids touching the immediate D3D
        // context while the host is still recording Direct2D backgrounds.
        std::vector<uint8_t> pixels(size_t(atlasWidth) * atlasHeight * 4);
        cybercanvas::Canvas layer;
        const cybercanvas::FrameBuffer output{atlasWidth, atlasHeight, atlasWidth * 4, pixels.size(), pixels.data(), 1};
        auto frame = layer.frame(output, {0, 0, double(atlasWidth), double(atlasHeight)});
        uint32_t x = 0;
        for (uint32_t size = 8; size <= bucket; size *= 2) {
            layer.oval(x + 1 + size / 2., 1 + size / 2., size / 2., size / 2., 0xffffffff);
            x += size + 2;
        }
        frame.finish();
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width = atlasWidth;
        texture.Height = atlasHeight;
        texture.ArraySize = texture.MipLevels = texture.SampleDesc.Count = 1;
        texture.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texture.Usage = D3D11_USAGE_IMMUTABLE;
        texture.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), atlasWidth * 4, 0};
        ComPtr<ID3D11Texture2D> image;
        checked(value.CreateTexture2D(&texture, &data, &image), "particle circle atlas");
        retain(image.Get(), textureLease.Get());
        checked(value.CreateShaderResourceView(image.Get(), nullptr, &circles), "particle circle atlas view");
        atlasBucket = bucket;
        counters.residentBytes = uint64_t(capacity) * sizeof(Particle) + 32768 + sizeof(GpuParticleParameters) + bytes;
    }

    static void retain(ID3D11DeviceChild* resource, IUnknown* token) {
        if (!token) {
            return;
        }
        static constexpr GUID key{0x0d25fe32, 0x26ea, 0x401b, {0xab, 0xfa, 0x56, 0x11, 0x94, 0x2d, 0xa5, 0x09}};
        checked(resource->SetPrivateDataInterface(key, token), "particle resource lease");
    }

    void render(const CdGpuPassContext& pass, const FrameView& frame, GpuParticleParameters parameters,
                const std::array<std::array<uint32_t, 256>, 32>& table, uint64_t revision) {
        auto& context = *static_cast<ID3D11DeviceContext*>(pass.commands);
        uint32_t bucket = 8;
        while (bucket < 6 * 1.88 * parameters.unit * parameters.dpi && bucket < 512) {
            bucket *= 2;
        }
        if (device.Get() != pass.device || capacity != frame.count) {
            initialize(*static_cast<ID3D11Device*>(pass.device), frame.count);
        }
        if (bucket != atlasBucket) {
            createAtlas(*device.Get(), bucket);
        }
        const auto uploading = timings ? Clock::now() : Clock::time_point{};
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (!frame.sampleMonotonicNs || stamp != frame.sampleMonotonicNs ||
            uploadedIdentity != reinterpret_cast<uintptr_t>(frame.particles.data())) {
            checked(context.Map(particles.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "particle snapshot map");
            std::memcpy(mapped.pData, frame.particles.data(), frame.count * sizeof(Particle));
            context.Unmap(particles.Get(), 0);
            stamp = frame.sampleMonotonicNs;
            uploadedIdentity = reinterpret_cast<uintptr_t>(frame.particles.data());
            ++counters.uploads;
            counters.uploadBytes += frame.count * sizeof(Particle);
        }
        if (paletteRevision != revision) {
            checked(context.Map(palette.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "particle palette map");
            std::memcpy(mapped.pData, table.data(), sizeof(table));
            context.Unmap(palette.Get(), 0);
            paletteRevision = revision;
        }
        parameters.atlasWidth = atlasWidth;
        parameters.atlasHeight = atlasHeight;
        checked(context.Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "particle parameters map");
        std::memcpy(mapped.pData, &parameters, sizeof(parameters));
        context.Unmap(constants.Get(), 0);
        if (timings) {
            counters.uploadNs += elapsed(uploading);
        }
        const auto submitting = timings ? Clock::now() : Clock::time_point{};
        const UINT stride = sizeof(Particle), offset = 0;
        context.IASetInputLayout(layout.Get());
        context.IASetVertexBuffers(0, 1, particles.GetAddressOf(), &stride, &offset);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context.VSSetShader(vertex.Get(), nullptr, 0);
        context.PSSetShader(pixel.Get(), nullptr, 0);
        context.GSSetShader(nullptr, nullptr, 0);
        context.HSSetShader(nullptr, nullptr, 0);
        context.DSSetShader(nullptr, nullptr, 0);
        context.VSSetConstantBuffers(0, 1, constants.GetAddressOf());
        context.PSSetConstantBuffers(0, 1, constants.GetAddressOf());
        context.VSSetShaderResources(0, 1, colors.GetAddressOf());
        context.PSSetShaderResources(1, 1, circles.GetAddressOf());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        context.RSSetState(raster.Get());
        const D3D11_VIEWPORT viewport{0, 0, float(pass.width), float(pass.height), 0, 1};
        context.RSSetViewports(1, &viewport);
        auto* target = static_cast<ID3D11RenderTargetView*>(pass.target);
        context.OMSetRenderTargets(1, &target, nullptr);
        context.OMSetBlendState(blend.Get(), nullptr, UINT_MAX);
        context.DrawInstanced(4, frame.count, 0, 0);
        if (timings) {
            counters.submitNs += elapsed(submitting);
        }
        ++counters.draws;
    }
};

GpuParticles::GpuParticles() : impl_(std::make_unique<Impl>()) {
    static_assert(sizeof(Particle) == 36 && offsetof(Particle, deltaX256) == 32);
    static_assert(sizeof(GpuParticleParameters) == 112);
    static_assert(kMaximumParticles <= 28800 && kMaximumNozzles <= 191);
}

GpuParticles::~GpuParticles() = default;

void GpuParticles::bind(const CdCreateContext& context, cybercanvas::ResourceAccount account) {
    impl_->reset();
    impl_->api = {};
    impl_->host = context.host_context;
    impl_->account = account;
    impl_->retryAfter = 0;
    if (context.host && context.host->struct_size >= sizeof(CdServiceHostApi)) {
        const auto* host = reinterpret_cast<const CdServiceHostApi*>(context.host);
        if (!host->query_service ||
            host->query_service(context.host_context, CD_SERVICE_GPU_PASS, 1, &impl_->api, sizeof(impl_->api)) !=
                CD_OK ||
            impl_->api.struct_size < sizeof(impl_->api) || impl_->api.version != 1) {
            impl_->api = {};
        }
    }
}

bool GpuParticles::available() const {
    return impl_->api.execute && GetTickCount64() >= impl_->retryAfter;
}

bool GpuParticles::draw(const FrameView& particles, GpuParticleParameters parameters,
                        const std::array<std::array<uint32_t, 256>, 32>& palette, uint64_t revision) {
    struct Request {
        Impl& self;
        const FrameView& frame;
        GpuParticleParameters parameters;
        const std::array<std::array<uint32_t, 256>, 32>& palette;
        uint64_t revision;
    } request{*impl_, particles, parameters, palette, revision};

    if (!available()) {
        return false;
    }
    const auto result = impl_->api.execute(
        impl_->host,
        [](void* context, const CdGpuPassContext* pass) -> CdResult {
            auto& request = *static_cast<Request*>(context);
            try {
                if (!pass || pass->struct_size < sizeof(*pass) || pass->version != 1 || !pass->device ||
                    !pass->commands || !pass->target) {
                    return CD_ERROR_ARGUMENT;
                }
                request.self.render(*pass, request.frame, request.parameters, request.palette, request.revision);
                return CD_OK;
            } catch (const std::exception& error) {
                if (request.self.counters.failures < 8) {
                    OutputDebugStringA(error.what());
                }
                return CD_ERROR_INTERNAL;
            }
        },
        &request, particles.count);
    if (result != CD_OK) {
        ++impl_->counters.failures;
        impl_->retryAfter = GetTickCount64() + 1000;
        impl_->reset();
    }
    return result == CD_OK;
}

void GpuParticles::reset() {
    impl_->reset();
    impl_->retryAfter = 0;
}

void GpuParticles::measure(bool enabled) {
    impl_->timings = enabled;
}

GpuParticleStats GpuParticles::stats() const {
    return impl_->counters;
}
}  // namespace fountains
