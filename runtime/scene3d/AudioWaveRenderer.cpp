#include "runtime/scene3d/AudioWaveRenderer.h"

#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/PipelineState.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Shader.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceBinding.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/ShaderResourceVariable.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Primitives/interface/DataBlob.h>
#include <DirectXMath.h>

#include <DiligentCore/Common/interface/BasicMath.hpp>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Graphics/GraphicsTools/interface/MapHelper.hpp>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

#include "plugins/beat-machine/AudioMotion.h"
#include "plugins/common/GradientPalette.h"
#include "runtime/scene3d/WorldProtocol.h"

namespace cd::scene3d {
namespace {
using namespace Diligent;
using namespace DirectX;
constexpr unsigned kHistory = 64;
constexpr float kFramingOverscan = 1.35f;

struct alignas(16) WaveFrame {
    XMFLOAT4X4 viewProjection;
    float4 viewport, parameters, appearance, primary, secondary, music, optics, gradient, palette;
    std::array<std::array<float4, 16>, kHistory> spectrum{};
    std::array<float4, kHistory> envelopes{};
};

static_assert(sizeof(WaveFrame) % 16 == 0 && sizeof(WaveFrame) < 65536);

float waveHash(unsigned value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return float(value & 0xffffffu) / 16777216.f;
}

void require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}
}  // namespace

struct AudioWaveRenderer::Impl {
    RefCntAutoPtr<IRenderDevice> device;
    RefCntAutoPtr<IDeviceContext> context;
    std::array<RefCntAutoPtr<IPipelineState>, 3> pipelines;
    std::array<RefCntAutoPtr<IShaderResourceBinding>, 3> bindings;
    std::array<RefCntAutoPtr<ITexture>, 3> images;
    RefCntAutoPtr<IBuffer> constants, drawConstants;
    WaveFrame frame{};
    musicpalette::HueDrift hueDrift;
    beatmachine::AudioMotion audio;
    std::array<float, 63> target{}, envelope{};
    std::array<float, kHistory> historyActivity{};
    std::array<std::array<float3, 256>, kHistory> fitHulls{};
    float3 framingAim{}, cameraEye{}, cameraTarget{};
    unsigned width, height, head = 0, sectors = 256;
    float pixelScale = 1, lineWidth = .8f, exposure = 1.2f, fill = .96f, fittedDistance = 0;
    float tunnelLength = 4.1f, projectedAspect = 0, retentionSeconds = 5;
    double lastTime = -1, inputTime = -10, historyClock = 0, phase = 0, manualUntil = -1;
    float gain = 1.8f, density = 1, radius = 1, glow = 1, amplitude = 1, propagation = 1, pulse = 0, retainedPulse = 0;
    float cameraSpeed = 1, actualYaw = .65f, actualPitch = .18f, actualDistance = 3.7f;
    float maximumRadius = 0;
    float flyBlend = 0, flyProgress = 0, headBlend = 0, viewDistance = 0;
    bool light = false, camera = true, flythrough = true, flyReverse = false, beatSync = true, freshInput = false;
    QString style = "tunnel", cameraPath = "side";
    std::uint64_t beats = 0, uploads = 0;

    Impl(IRenderDevice* graphics, IDeviceContext* immediate, unsigned w, unsigned h);
    void update(double seconds);
    void createPipeline(unsigned index);
    void refreshHull(unsigned row);
};

AudioWaveRenderer::Impl::Impl(IRenderDevice* graphics, IDeviceContext* immediate, unsigned w, unsigned h)
    : device(graphics), context(immediate), width(w), height(h) {
    BufferDesc buffer;
    buffer.Name = "Audio wave bounded spectrum history";
    buffer.Size = sizeof(WaveFrame);
    buffer.Usage = USAGE_DYNAMIC;
    buffer.BindFlags = BIND_UNIFORM_BUFFER;
    buffer.CPUAccessFlags = CPU_ACCESS_WRITE;
    device->CreateBuffer(buffer, nullptr, &constants);
    buffer.Name = "Audio wave draw kind";
    buffer.Size = sizeof(float4);
    device->CreateBuffer(buffer, nullptr, &drawConstants);
    require(constants && drawConstants, "Audio wave constant allocation failed");
    TextureDesc image;
    image.Name = "Audio waves HDR radiance";
    image.Type = RESOURCE_DIM_TEX_2D;
    image.Width = w;
    image.Height = h;
    image.Format = TEX_FORMAT_RGBA16_FLOAT;
    image.BindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
    device->CreateTexture(image, nullptr, &images[0]);
    image.Width = std::max(1u, w / 2);
    image.Height = std::max(1u, h / 2);
    for (unsigned i = 1; i < 3; ++i) {
        image.Name = i == 1 ? "Audio wave horizontal bloom" : "Audio wave vertical bloom";
        device->CreateTexture(image, nullptr, &images[i]);
    }
    require(images[0] && images[1] && images[2], "Audio wave HDR targets unavailable");
    pixelScale = std::clamp(float(w) / 308, .5f, 4.f);
    for (unsigned i = 0; i < 3; ++i) {
        createPipeline(i);
    }
    for (unsigned row = 0; row < kHistory; ++row) {
        refreshHull(row);
    }
    frame.primary = {155.f / 255, 185.f / 255, 1, 1};
    frame.secondary = {120.f / 255, 114.f / 255, 232.f / 255, 1};
}

void AudioWaveRenderer::Impl::refreshHull(unsigned row) {
    const auto signal = frame.envelopes[row];
    const bool tunnel = style == "tunnel";
    const float seed = waveHash(row + 11) * 6.28f;
    const auto band = [&](unsigned i) {
        return frame.spectrum[row][i / 4][i % 4];
    };
    for (unsigned i = 0; i < 256; ++i) {
        float angle = float(i) * XM_2PI / 128;
        if (i >= 128) {
            // Include every FFT knot as well as uniform angular samples, so a
            // narrow spectral spike does not inflate the whole enclosing disc.
            const float knot = float(std::clamp(int((i - 128) % 64) + 1, 1, 62));
            const float principal = std::acos(std::clamp(2 * (knot - 1) / 61 - 1, -1.f, 1.f));
            const float targetAngle = (i - 128) / 64 ? XM_2PI - principal : principal;
            angle = targetAngle;
            for (unsigned step = 0; step < 5; ++step) {
                const float mappingPhase = angle * 2 + waveHash(row) * 4;
                angle -= (angle + .27f * std::sin(mappingPhase) - targetAngle) / (1 + .54f * std::cos(mappingPhase));
            }
        }
        const float bin = (.5f + .5f * std::cos(angle + .27f * std::sin(angle * 2 + waveHash(row) * 4))) * 61 + 1;
        const unsigned low = std::min(62u, unsigned(bin));
        const float wave = band(low) + (band(std::min(62u, low + 1)) - band(low)) * (bin - low);
        const float hullRadius = std::min(
            1.48f, .028f + .38f * std::pow(signal.x, 1.4f) + .20f * std::pow(signal.z, 1.4f) + .12f * signal.w +
                       (tunnel ? .25f : .48f) * std::pow(wave, 1.8f) * amplitude + .70f * signal.y + .018f * signal.z);
        const float heading = angle + (tunnel ? .035f : .10f) * wave * std::sin(angle * 5 + seed);
        const float uncertainty = hullRadius * (XM_PI / 128 * .6f);
        fitHulls[row][i] = {hullRadius * std::cos(heading), hullRadius * std::sin(heading), uncertainty};
    }
}

void AudioWaveRenderer::Impl::createPipeline(unsigned index) {
    ShaderCreateInfo source;
    source.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    source.ShaderCompiler = SHADER_COMPILER_FXC;
    source.HLSLVersion = {5, 0};
    source.Desc.UseCombinedTextureSamplers = true;
    source.Source = audioWaveShaderSource();
    RefCntAutoPtr<IShader> vs, ps;
    RefCntAutoPtr<IDataBlob> errors;
    for (unsigned stage = 0; stage < 2; ++stage) {
        source.Desc.ShaderType = stage ? SHADER_TYPE_PIXEL : SHADER_TYPE_VERTEX;
        source.Desc.Name = source.EntryPoint = stage        ? (index == 0   ? "wavePS"
                                                               : index == 1 ? "blurPS"
                                                                            : "compositePS")
                                               : index == 0 ? "waveVS"
                                                            : "fullVS";
        errors.Release();
        device->CreateShader(source, stage ? &ps : &vs, &errors);
        if (!(stage ? ps : vs)) {
            const auto* error = errors ? static_cast<const char*>(errors->GetConstDataPtr()) : "no shader output";
            throw std::runtime_error(std::string(source.EntryPoint) + ": " +
                                     std::string(error, strnlen_s(error, 4096)));
        }
    }
    GraphicsPipelineStateCreateInfo info;
    info.PSODesc.Name = index == 0   ? "Audio wave HDR geometry"
                        : index == 1 ? "Bounded half-resolution bloom"
                                     : "Premultiplied audio wave tone mapping";
    info.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    info.pVS = vs;
    info.pPS = ps;
    auto& g = info.GraphicsPipeline;
    g.NumRenderTargets = 1;
    g.RTVFormats[0] = index == 2 ? TEX_FORMAT_BGRA8_UNORM : TEX_FORMAT_RGBA16_FLOAT;
    g.DSVFormat = index == 2 ? TEX_FORMAT_D32_FLOAT : TEX_FORMAT_UNKNOWN;
    g.SmplDesc.Count = index == 2 ? 4 : 1;
    g.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    g.RasterizerDesc.CullMode = CULL_MODE_NONE;
    g.DepthStencilDesc.DepthEnable = false;
    g.DepthStencilDesc.DepthWriteEnable = false;
    if (index == 0) {
        auto& blend = g.BlendDesc.RenderTargets[0];
        blend.BlendEnable = true;
        blend.SrcBlend = blend.SrcBlendAlpha = BLEND_FACTOR_ONE;
        blend.DestBlend = blend.DestBlendAlpha = BLEND_FACTOR_ONE;
    }
    const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_PIXEL, "sourceTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_PIXEL, "bloomTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
    SamplerDesc sampler;
    sampler.MinFilter = sampler.MagFilter = sampler.MipFilter = FILTER_TYPE_LINEAR;
    sampler.AddressU = sampler.AddressV = TEXTURE_ADDRESS_CLAMP;
    const ImmutableSamplerDesc samplers[] = {{SHADER_TYPE_PIXEL, "sourceTexture", sampler},
                                             {SHADER_TYPE_PIXEL, "bloomTexture", sampler}};
    if (index) {
        info.PSODesc.ResourceLayout.Variables = variables;
        info.PSODesc.ResourceLayout.NumVariables = index;
        info.PSODesc.ResourceLayout.ImmutableSamplers = samplers;
        info.PSODesc.ResourceLayout.NumImmutableSamplers = index;
    }
    device->CreateGraphicsPipelineState(info, &pipelines[index]);
    require(pipelines[index] != nullptr, "Audio wave pipeline unavailable");
    for (auto stage : {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL}) {
        if (auto* variable = pipelines[index]->GetStaticVariableByName(stage, "WaveFrame")) {
            variable->Set(constants);
        }
        if (auto* variable = pipelines[index]->GetStaticVariableByName(stage, "WaveDraw")) {
            variable->Set(drawConstants);
        }
    }
    pipelines[index]->CreateShaderResourceBinding(&bindings[index], true);
    require(bindings[index] != nullptr, "Audio wave resource binding unavailable");
}

void AudioWaveRenderer::Impl::update(double seconds) {
    const double dt = lastTime < 0 ? 1. / 60 : std::clamp(seconds - lastTime, 0., .1);
    lastTime = seconds;
    if (freshInput) {
        inputTime = seconds;
        freshInput = false;
    }
    const bool stale = seconds - inputTime > .3;
    audio.advance(dt, stale, gain);
    const auto& sound = audio.signal();
    pulse *= float(std::exp(-dt / .13));
    if (sound.beat != beats) {
        beats = sound.beat;
        if (beatSync && !stale) {
            pulse = float(sound.strength);
            retainedPulse = std::max(retainedPulse, pulse);
        }
    }
    for (size_t i = 0; i < envelope.size(); ++i) {
        envelope[i] = stale || target[i] < .0015f ? 0 : float(-std::expm1(-double(target[i]) * gain * 5));
    }
    historyClock += dt * propagation * kHistory / retentionSeconds;
    while (historyClock >= 1) {
        historyClock -= 1;
        head = (head + 1) % kHistory;
        for (unsigned i = 0; i < 64; ++i) {
            frame.spectrum[head][i / 4][i % 4] = i < 63 ? envelope[i] : 0;
        }
        historyActivity[head] = *std::max_element(envelope.begin(), envelope.end());
        frame.envelopes[head] = {float(sound.bass), std::max(pulse, retainedPulse), float(sound.middle),
                                 float(sound.high)};
        retainedPulse = 0;
        refreshHull(head);
    }
    frame.music = {pulse, float(sound.bass), float(sound.middle), float(sound.high)};
    maximumRadius = 0;
    for (const auto& row : frame.envelopes) {
        maximumRadius = std::max(maximumRadius, row.x * .30f + row.y * .40f);
    }
}

AudioWaveRenderer::AudioWaveRenderer(IRenderDevice* device, IDeviceContext* context, unsigned width, unsigned height)
    : impl_(std::make_unique<Impl>(device, context, width, height)) {}

AudioWaveRenderer::~AudioWaveRenderer() = default;

void AudioWaveRenderer::command(const QJsonObject& command) {
    const auto bytes = QJsonDocument(command).toJson(QJsonDocument::Compact);
    const auto checked = parseWorldCommand(bytes.constData(), uint32_t(bytes.size()));
    require(checked.value("type") == "audio-waves", "Non-wave command sent to audio waves");
    auto& p = *impl_;
    const auto bands = checked.value("bands").toArray();
    for (unsigned i = 0; i < 63; ++i)
        p.target[i] = float(bands[i].toDouble());
    p.audio.feed(p.target, unsigned(checked.value("sample_rate").toInt(48000)));
    p.freshInput = true;
    p.gain = float(checked.value("gain").toDouble(1.8));
    // Split the extra area between more samples and a larger footprint per particle.
    // Logical cells keep the distribution independent of monitor DPI.
    const float countScale = std::sqrt(float(checked.value("footprint_cells").toDouble(8)) / 8.f);
    p.density = float(checked.value("density").toDouble(1)) * countScale;
    p.pixelScale = float(checked.value("pixel_scale").toDouble(p.pixelScale));
    p.lineWidth = float(checked.value("line_width").toDouble(.8));
    p.exposure = float(checked.value("exposure").toDouble(1.2));
    p.fill = float(checked.value("fill").toDouble(.96));
    p.radius = float(checked.value("point_size").toDouble(1)) * std::sqrt(countScale);
    p.glow = float(checked.value("glow").toDouble(1));
    const float nextAmplitude = float(checked.value("amplitude").toDouble(1));
    const QString style = checked.value("style").toString("tunnel");
    if (nextAmplitude != p.amplitude || style != p.style) {
        p.amplitude = nextAmplitude;
        p.style = style;
        for (unsigned row = 0; row < kHistory; ++row) {
            p.refreshHull(row);
        }
    }
    p.propagation = float(checked.value("propagation").toDouble(1));
    p.retentionSeconds = float(checked.value("retention_seconds").toDouble(5));
    p.beatSync = checked.value("beat_sync").toBool(true);
    p.camera = checked.value("camera_motion").toBool(true);
    p.flythrough = checked.value("camera_flythrough").toBool(true);
    p.cameraSpeed = float(checked.value("camera_speed").toDouble(1));
    p.cameraPath = checked.value("camera_path").toString("side");
    p.light = checked.value("light").toBool();
    for (auto pair : {std::pair{"color", &p.frame.primary}, std::pair{"accent", &p.frame.secondary},
                      std::pair{"gradient_color", &p.frame.gradient}}) {
        const auto color = checked.value(pair.first).toArray();
        if (color.size() == 3)
            *pair.second = {float(color[0].toDouble()), float(color[1].toDouble()), float(color[2].toDouble()), 1};
    }
    p.frame.palette.y = checked.value("random_palette").toBool() ? 1.f : 0.f;
    p.frame.gradient.w = checked.value("flow_gradient").toBool() ? 1.f : 0.f;
}

void AudioWaveRenderer::render(ITextureView* color, ITextureView* depth, double seconds, double realSeconds, float yaw,
                               float pitch, float distance) {
    auto& p = *impl_;
    const double dt = p.lastTime < 0 ? 0 : std::clamp(realSeconds - p.lastTime, 0., .1);
    p.update(realSeconds);
    float automaticBlend = 0;
    const auto smooth = [](float value) {
        value = std::clamp(value, 0.f, 1.f);
        return value * value * (3 - 2 * value);
    };
    float headShot = 0;
    const float aspect = float(p.width) / p.height;
    const bool tunnel = p.style == "tunnel", halo = p.style == "halo";
    if (p.camera && realSeconds >= p.manualUntil) {
        p.phase += dt * .22 * p.cameraSpeed;
        const float t = float(std::clamp((realSeconds - p.manualUntil) / 1.5, 0., 1.));
        const float blend = t * t * (3 - 2 * t);
        automaticBlend = blend;
        if (tunnel) {
            headShot = blend * smooth((float(std::cos(p.phase)) + .24f) / .85f);
        }
        const bool side = p.cameraPath == "side";
        const float maximumSideYaw = .9f * std::atan(1 / (.41421356f * std::max(1.f, aspect)));
        const float tunnelYaw =
            (.74f + .29f * float(std::sin(p.phase * .85))) * std::min(1.f, 1.7f / std::max(aspect, 1 / aspect));
        // Move to the emitter side for the close shot so fresh crests open away from the lens.
        const float headYaw = -.66f + .46f * float(std::sin(p.phase * .56));
        const float targetYaw = side && tunnel ? std::lerp(tunnelYaw, headYaw, headShot)
                                : side         ? std::clamp(yaw, maximumSideYaw * .50f, maximumSideYaw * .68f) +
                                             float(std::sin(p.phase * .85)) * maximumSideYaw * .30f
                                       : yaw + float(p.phase);
        yaw += (targetYaw - yaw) * blend;
        pitch += float(std::sin(p.phase * .7)) * (side ? .22f : .30f) * blend;
        distance += float(1 - std::cos(p.phase * .65)) * (side ? .22f : .20f) * blend;
    }
    pitch = std::clamp(pitch, -1.f, 1.f);
    distance = std::clamp(distance, 3.7f, 8.f);
    p.actualYaw = yaw;
    p.actualPitch = pitch;
    p.actualDistance = distance;
    if (p.cameraPath == "side" && p.style == "tunnel") {
        const bool portrait = aspect < 1;
        float targetLength = std::clamp(2.7f + 1.4f * std::max(aspect, 1 / aspect), .8f, 14.f);
        if (p.projectedAspect > .01f) {
            // A panoramic view foreshortens the fading end of the visible beam.
            const float longAspect = aspect + .42f * std::max(0.f, aspect - 1.7f);
            const float correction = portrait ? p.projectedAspect / aspect : longAspect / p.projectedAspect;
            targetLength = std::clamp(p.tunnelLength * std::sqrt(std::clamp(correction, .5f, 2.f)), .8f, 14.f);
        }
        p.tunnelLength += (targetLength - p.tunnelLength) * float(1 - std::exp(-dt / .35));
    } else {
        p.tunnelLength = 5.6f;
    }
    const float3 direction{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    const float3 rightBase{std::cos(yaw), 0, -std::sin(yaw)};
    const auto upBase = cross(direction, rightBase);
    // Compose the projected axis against the long edge, with room for the near rim.
    const float bank = automaticBlend * (.25f + .04f * float(std::sin(p.phase * .6))) /
                       std::max(1.f, std::max(aspect, 1 / aspect) * .55f);
    const float roll = tunnel ? (aspect < 1 ? -XM_PIDIV2 : 0.f) +
                                    (p.cameraPath == "side" ? std::atan2(upBase.x, rightBase.x) + bank : 0.f)
                              : 0.f;
    const auto right = rightBase * std::cos(roll) + upBase * std::sin(roll);
    const auto up = upBase * std::cos(roll) - rightBase * std::sin(roll);
    const float padding = (2.2f * p.radius + 4.5f * p.glow + 2) * p.pixelScale;
    const float tanX = .41421356f * aspect * std::max(.4f, 1 - 2 * padding / p.width);
    const float tanY = .41421356f * std::max(.4f, 1 - 2 * padding / p.height);
    const float normalX = std::sqrt(1 + 1 / (tanX * tanX)), normalY = std::sqrt(1 + 1 / (tanY * tanY));
    float left = -100, rightEdge = -100, top = -100, bottom = -100;
    float minX = 100, maxX = -100, minY = 100, maxY = -100;
    const float previousAimX = dot(right, p.framingAim), previousAimY = dot(up, p.framingAim);
    const float previousEyeDepth = p.fittedDistance * (distance / 3.7f);
    const auto include = [&](const float3& point, float guard) {
        const float x = dot(right, point), y = dot(up, point), z = dot(direction, point);
        const float depth = p.fittedDistance > .1f ? std::max(.1f, previousEyeDepth - z) : 1.f;
        minX = std::min(minX, (x - previousAimX - guard) / depth);
        maxX = std::max(maxX, (x - previousAimX + guard) / depth);
        minY = std::min(minY, (y - previousAimY - guard) / depth);
        maxY = std::max(maxY, (y - previousAimY + guard) / depth);
        rightEdge = std::max(rightEdge, z + x / tanX + guard * normalX);
        left = std::max(left, z - x / tanX + guard * normalX);
        top = std::max(top, z + y / tanY + guard * normalY);
        bottom = std::max(bottom, z - y / tanY + guard * normalY);
    };
    for (unsigned ring = 0; ring < kHistory; ++ring) {
        const float u = (ring + p.historyClock) / kHistory;
        const unsigned row = (p.head + kHistory - ring) % kHistory;
        const auto signal = p.frame.envelopes[row];
        const float scatter = tunnel ? .012f : .05f;
        const float t = std::clamp((u - .84f) / .16f, 0.f, 1.f);
        // Match the shader's narrow carrier and wider travelling wavefronts.
        const float crest = std::max(signal.y, .62f * std::pow(std::cos(row * XM_PI / 16), 8.f));
        const float carrier = .34f + .66f * crest;
        const float growth = (1 - std::exp(-u * 7)) * (.52f + .48f * u) * (1 - .24f * t * t * (3 - 2 * t)) * carrier;
        const float tilt = u * .9f + .14f * std::sin(float(seconds) * .3f) * signal.z;
        const float cosine = std::cos(u * XM_PI * 6), sine = std::sin(u * XM_PI * 6);
        const float turn = .075f * std::sin(float(seconds) * .5f + u * 8) * signal.z;
        const float turnCos = std::cos(turn), turnSin = std::sin(turn), tiltCos = std::cos(tilt),
                    tiltSin = std::sin(tilt);
        const float vortexX = .7f * std::sin(u * XM_2PI);
        for (unsigned sample = 0; sample < p.fitHulls[row].size(); ++sample) {
            const auto cached = p.fitHulls[row][sample];
            const float3 h{cached.x * turnCos - cached.y * turnSin, cached.x * turnSin + cached.y * turnCos, cached.z};
            float3 point;
            float guard = scatter;
            if (tunnel) {
                point = {-p.tunnelLength * .5f + p.tunnelLength * u, h.x * growth, h.y * growth};
                guard += h.z * growth + .055f * p.historyActivity[row];
            } else if (halo) {
                const float radius = std::sqrt(h.x * h.x + h.y * h.y);
                const float scale = (1 + .32f / radius) * (1 - .42f * u);
                const float y = h.y * scale, z = (u - .5f) * .7f;
                point = {h.x * scale, y * tiltCos - z * tiltSin, y * tiltSin + z * tiltCos};
                guard += h.z * scale;
            } else {
                point = {vortexX + .55f * (h.x * cosine - h.y * sine), -1.9f + 3.8f * u,
                         .55f * (h.x * sine + h.y * cosine)};
                guard += h.z * .55f;
            }
            include(point, guard);
            if (sample < 128 && sample % 16 == 0) {
                const unsigned id = row * 8 + sample / 16;
                const float jitter = waveHash(id + 17);
                if (jitter >= (tunnel ? .78f : .45f) && (!tunnel || sample != 0)) {
                    const float3 shift{waveHash(id + 41) - .5f, waveHash(id + 71) - .5f, waveHash(id + 91) - .5f};
                    const float size = tunnel ? .09f + .08f * crest : .10f + signal.y * .16f;
                    const float rim = tunnel ? 1 + .35f * jitter : 1.f;
                    include(float3{point.x, point.y * rim, point.z * rim} + shift * size, guard - scatter);
                }
            }
        }
    }
    p.projectedAspect = (maxX - minX) / std::max(.01f, maxY - minY);
    const float targetX = tanX * (rightEdge - left) * .5f, targetY = tanY * (top - bottom) * .5f;
    const float ease = p.fittedDistance <= 0 ? 1.f : float(1 - std::exp(-dt / .40));
    const float aimX = dot(right, p.framingAim) + (targetX - dot(right, p.framingAim)) * ease;
    const float aimY = dot(up, p.framingAim) + (targetY - dot(up, p.framingAim)) * ease;
    const auto aim = right * aimX + up * aimY;
    p.framingAim = aim;
    const float fit =
        std::max({.5f, rightEdge - aimX / tanX, left + aimX / tanX, top - aimY / tanY, bottom + aimY / tanY});
    // Fit the luminous body more closely; the outer rings and bloom may cross
    // the viewport slightly instead of shrinking the whole scene for them.
    const float overscan = tunnel && aspect >= 1
                               ? std::min(kFramingOverscan, 1.24f + .10f * std::max(0.f, aspect - 1.7f))
                               : kFramingOverscan;
    const float wanted = fit / (p.fill * overscan);
    if (p.fittedDistance <= 0) {
        p.fittedDistance = wanted;
    } else {
        const float eased = p.fittedDistance + (wanted - p.fittedDistance) * float(1 - std::exp(-dt / .65));
        p.fittedDistance = std::max(.5f, eased);
    }
    const float cameraDistance = p.fittedDistance * (distance / 3.7f);
    auto eye = aim + direction * cameraDistance;
    auto cameraLook = aim;
    auto cameraUp = up;
    p.headBlend = tunnel && p.camera ? std::lerp(p.headBlend, headShot, float(1 - std::exp(-dt / .4))) : 0;
    if (p.headBlend > .0001f) {
        const float headDistance = std::clamp(.39f + .34f * p.tunnelLength, .75f, 2.5f) * (distance / 3.7f);
        const float lead = std::min(.13f * p.tunnelLength, .28f * headDistance);
        const float3 headTarget{-.5f * p.tunnelLength + lead, 0, 0};
        cameraLook = aim * (1 - p.headBlend) + headTarget * p.headBlend;
        eye = cameraLook + direction * std::lerp(cameraDistance, headDistance, p.headBlend);
    }
    // Three exterior orbits per tunnel tour, with a short interior pass near its end.
    const double tour = p.phase / (tunnel ? 3 * XM_2PI : XM_2PI);
    const float cycle = float(std::fmod(tour, 1.));
    const float arrival = tunnel ? smooth((cycle - .89f) / .019f) : smooth((cycle - .18f) / .16f);
    const float departure = tunnel ? smooth((cycle - .951f) / .025f) : smooth((cycle - .78f) / .16f);
    const float visit = p.flythrough ? automaticBlend * arrival * (1 - departure) : 0;
    if (visit > .001f) {
        p.flyProgress = std::clamp(tunnel ? (cycle - .909f) / .042f : (cycle - .28f) / .54f, 0.f, 1.f);
        p.flyReverse = (static_cast<std::uint64_t>(tour) & 1) != 0;
    }
    p.flyBlend += (visit - p.flyBlend) * float(1 - std::exp(-dt / .35));
    if (!p.camera) {
        p.flyBlend = 0;
    }
    if (p.flyBlend > .0001f) {
        const float travel = -.12f + 1.24f * p.flyProgress;
        const float u = p.flyReverse ? 1 - travel : travel;
        const float heading = p.flyReverse ? -1.f : 1.f;
        const float wobble = float(p.phase);
        const float turn =
            XM_PI * (halo ? smooth((p.flyProgress - .30f) / .36f) : smooth((p.flyProgress - .58f) / .27f));
        float3 nearEye, nearTarget, nearUp{0, 1, 0};
        if (tunnel) {
            nearEye = {-p.tunnelLength * .5f + p.tunnelLength * u, .10f * std::sin(wobble * 1.2f),
                       .14f * std::cos(wobble * .9f)};
            nearTarget = nearEye + float3{p.tunnelLength * .20f * heading * std::cos(turn), -.04f,
                                          p.tunnelLength * .20f * std::sin(turn) - .07f};
        } else if (halo) {
            nearEye = {.08f * std::sin(wobble), .06f * std::cos(wobble * 1.4f), 2.2f - 4.4f * u};
            nearTarget = nearEye + float3{.8f * std::sin(turn), -.02f, -.8f * heading * std::cos(turn)};
        } else {
            nearEye = {.7f * std::sin(u * XM_2PI), -2.4f + 4.8f * u, .05f * std::cos(wobble)};
            nearTarget = nearEye + float3{.02f, .8f * heading * std::cos(turn), .8f * std::sin(turn)};
            nearUp = {0, -heading * std::sin(turn), std::cos(turn)};
        }
        eye = eye * (1 - p.flyBlend) + nearEye * p.flyBlend;
        cameraLook = cameraLook * (1 - p.flyBlend) + nearTarget * p.flyBlend;
        cameraUp = cameraUp * (1 - p.flyBlend) + nearUp * p.flyBlend;
    }
    p.cameraEye = eye;
    p.cameraTarget = cameraLook;
    p.viewDistance = std::sqrt(dot(eye - cameraLook, eye - cameraLook));
    const auto view =
        XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorSet(cameraLook.x, cameraLook.y, cameraLook.z, 1),
                         XMVectorSet(cameraUp.x, cameraUp.y, cameraUp.z, 0));
    XMStoreFloat4x4(&p.frame.viewProjection, view * XMMatrixPerspectiveFovRH(XM_PI / 4, aspect, .05f, 40));
    if (p.frame.palette.y > 0 && p.frame.gradient.w > 0) {
        p.frame.palette.x = p.hueDrift.offset(seconds);
    }
    p.sectors = 2 * unsigned(std::lround(128 * p.density));
    p.frame.viewport = {float(p.width), float(p.height), p.pixelScale, float(p.historyClock)};
    p.frame.parameters = {float(seconds),
                          p.style == "halo"     ? 1.f
                          : p.style == "vortex" ? 2.f
                                                : 0.f,
                          float(p.head), float(p.sectors)};
    p.frame.appearance = {p.radius, p.glow, p.amplitude, p.light ? 1.f : 0.f};
    p.frame.optics = {p.lineWidth, p.exposure, p.tunnelLength, p.viewDistance};
    {
        MapHelper<WaveFrame> mapped(p.context, p.constants, MAP_WRITE, MAP_FLAG_DISCARD);
        *mapped = p.frame;
    }
    const float clear[] = {0, 0, 0, 0};
    auto* radiance = p.images[0]->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    p.context->SetRenderTargets(1, &radiance, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    Viewport viewport{p.width, p.height};
    p.context->SetViewports(1, &viewport, p.width, p.height);
    p.context->ClearRenderTarget(radiance, clear, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    p.context->SetPipelineState(p.pipelines[0]);
    p.context->CommitShaderResources(p.bindings[0], RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const std::array<unsigned, 6> counts{
        kHistory * p.sectors, kHistory * p.sectors / 2, (kHistory - 1) * 16, 1, kHistory * 8, 1};
    for (unsigned pass = 0; pass < counts.size(); ++pass) {
        {
            MapHelper<float4> mapped(p.context, p.drawConstants, MAP_WRITE, MAP_FLAG_DISCARD);
            *mapped = {float(pass), 0, 0, 0};
        }
        DrawAttribs draw;
        draw.NumVertices = 6;
        draw.NumInstances = counts[pass];
        draw.Flags = DRAW_FLAG_VERIFY_ALL;
        p.context->Draw(draw);
    }
    const unsigned bw = std::max(1u, p.width / 2), bh = std::max(1u, p.height / 2);
    for (unsigned pass = 0; pass < 2; ++pass) {
        auto* target = p.images[pass + 1]->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
        p.context->SetRenderTargets(1, &target, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        viewport = Viewport{bw, bh};
        p.context->SetViewports(1, &viewport, bw, bh);
        p.bindings[1]
            ->GetVariableByName(SHADER_TYPE_PIXEL, "sourceTexture")
            ->Set(p.images[pass]->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        {
            MapHelper<float4> mapped(p.context, p.drawConstants, MAP_WRITE, MAP_FLAG_DISCARD);
            *mapped = {0, pass == 0 ? 2.f / p.width : 0, pass == 1 ? 1.f / bh : 0, 0};
        }
        p.context->SetPipelineState(p.pipelines[1]);
        p.context->CommitShaderResources(p.bindings[1], RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DrawAttribs draw;
        draw.NumVertices = 3;
        draw.Flags = DRAW_FLAG_VERIFY_ALL;
        p.context->Draw(draw);
    }
    auto* colorTarget = color;
    p.context->SetRenderTargets(1, &colorTarget, depth, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    viewport = Viewport{p.width, p.height};
    p.context->SetViewports(1, &viewport, p.width, p.height);
    p.bindings[2]
        ->GetVariableByName(SHADER_TYPE_PIXEL, "sourceTexture")
        ->Set(p.images[0]->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
    p.bindings[2]
        ->GetVariableByName(SHADER_TYPE_PIXEL, "bloomTexture")
        ->Set(p.images[2]->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
    p.context->SetPipelineState(p.pipelines[2]);
    p.context->CommitShaderResources(p.bindings[2], RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs draw;
    draw.NumVertices = 3;
    draw.Flags = DRAW_FLAG_VERIFY_ALL;
    p.context->Draw(draw);
    p.uploads = sizeof(WaveFrame) + 8 * sizeof(float4);
}

std::array<float, 3> AudioWaveRenderer::beginManualCamera() {
    auto& p = *impl_;
    p.manualUntil = std::max(0., p.lastTime) + 4;
    p.phase = 0;
    return {p.actualYaw, p.actualPitch, p.actualDistance};
}

QJsonObject AudioWaveRenderer::information() const {
    const auto& p = *impl_;
    return {{"version", 1},
            {"style", p.style},
            {"particles", int(kHistory * p.sectors / 2)},
            {"pointSize", p.radius},
            {"historyRows", int(kHistory)},
            {"historySeconds", p.retentionSeconds / p.propagation},
            {"retainedActivity", *std::max_element(p.historyActivity.begin(), p.historyActivity.end())},
            {"tunnelLength", p.tunnelLength},
            {"framingAspect", p.projectedAspect},
            {"bass", p.audio.signal().bass},
            {"beatCount", double(p.beats)},
            {"beatPulse", p.pulse},
            {"waveExpansion", p.maximumRadius},
            {"cameraMotion", p.camera},
            {"cameraPath", p.cameraPath},
            {"cameraFlythrough", p.flythrough},
            {"cameraInside", p.flyBlend > .9f && p.flyProgress > .1f && p.flyProgress < .9f},
            {"cameraVisitBlend", p.flyBlend},
            {"cameraHeadBlend", p.headBlend * (1 - p.flyBlend)},
            {"cameraEye", QJsonArray{p.cameraEye.x, p.cameraEye.y, p.cameraEye.z}},
            {"cameraTarget", QJsonArray{p.cameraTarget.x, p.cameraTarget.y, p.cameraTarget.z}},
            {"cameraViewDistance", p.viewDistance},
            {"cameraYaw", p.actualYaw},
            {"cameraPitch", p.actualPitch},
            {"cameraDistance", p.actualDistance},
            {"uploadBytes", QString::number(p.uploads)},
            {"vertexBufferUploads", 0},
            {"hdrBloom", true},
            {"fill", p.fill},
            {"fittedDistance", p.fittedDistance},
            {"bloomWidth", int(std::max(1u, p.width / 2))}};
}

std::uint64_t AudioWaveRenderer::gpuBytes() const {
    return sizeof(WaveFrame) + sizeof(float4) + uint64_t(impl_->width) * impl_->height * 8 +
           uint64_t(std::max(1u, impl_->width / 2)) * std::max(1u, impl_->height / 2) * 16;
}

bool AudioWaveRenderer::active() const {
    const auto& p = *impl_;
    return p.camera || p.audio.active() || *std::max_element(p.envelope.begin(), p.envelope.end()) > .001f ||
           *std::max_element(p.historyActivity.begin(), p.historyActivity.end()) > .001f;
}
}  // namespace cd::scene3d
