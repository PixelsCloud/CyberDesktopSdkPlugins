#include "runtime/scene3d/FountainRenderer.h"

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
#include <QRandomGenerator>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/beat-machine/AudioMotion.h"
#include "plugins/particle-fountains/AudioResponse.h"
#include "plugins/particle-fountains/Choreography.h"
#include "plugins/particle-fountains/Model.h"
#include "runtime/scene3d/FountainShaders.h"
#include "runtime/scene3d/WorldProtocol.h"

namespace cd::scene3d {
namespace {
using namespace Diligent;
using namespace DirectX;
constexpr unsigned kNozzles = 27, kHistory = 240, kParticles = 6144, kSegments = 40;
constexpr float kGravity = 5.8f, kWater = .135f, kPi = 3.14159265359f;

struct InstanceData {
    float4 first, second, color, extra;
};

struct Launch {
    float3 position, velocity, color;
    float radius = .01f;
};

struct alignas(16) FrameConstants {
    XMFLOAT4X4 viewProjection;
    float4 eyeTime, right, up, parameters, viewport, tint, rhythm;
    std::array<float4, kNozzles> nozzles, colors, directions;
};

static_assert(sizeof(FrameConstants) % 16 == 0 && sizeof(InstanceData) == 64);

void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

float random(unsigned value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return float(value & 0xffffffu) / 16777216.f;
}

float flight(const Launch& launch) {
    return (launch.velocity.y + std::sqrt(launch.velocity.y * launch.velocity.y +
                                          2 * kGravity * std::max(0.f, launch.position.y - kWater))) /
           kGravity;
}

float3 position(const Launch& launch, float age) {
    return launch.position + launch.velocity * age - float3{0, .5f * kGravity * age * age, 0};
}

float3 formationLanding(unsigned formation, unsigned group, unsigned index, float phase, float swing, float opening) {
    const float angle = 2 * kPi * index / (group == 0 ? 3 : group == 1 ? 8 : 16);
    const float3 radial{std::cos(angle), 0, std::sin(angle)}, tangent{-radial.z, 0, radial.x};
    const float sign = index % 2 ? -1.f : 1.f;
    const float lead = phase - index * (group == 2 ? .40f : .65f);
    if (group == 0) {
        const float lane = float(index) - 1;
        switch (formation) {
            case 0:
                return {lane * (.35f + .65f * opening), 0, .30f * std::sin(phase)};
            case 1:
                return {sign * .95f * std::cos(phase), 0, .35f * std::sin(phase + angle)};
            case 2:
                return {.95f * std::sin(lead), 0, .30f * lane};
            case 3:
                return {.95f * std::sin(phase), 0, .22f * lane};
            case 4:
                return {sign * .95f * std::sin(phase), 0, .35f * std::cos(phase)};
            case 5:
                return {std::cos(phase + angle) * .95f, 0, std::sin(phase + angle) * .95f};
            case 6:
                return radial * (.15f + .85f * (.5f + .5f * std::cos(phase))) + tangent * .15f * swing;
            case 7:
                return {.92f * std::sin(phase + angle), 0, .55f * std::sin(phase * 1.3f - angle)};
            default:
                return {std::cos(phase * .7f + angle), 0, std::sin(phase * .7f + angle)};
        }
    }
    switch (formation) {
        case 0:
            return radial * (.10f + .90f * std::cos(phase)) + tangent * .45f * std::sin(phase + angle * .5f);
        case 1:
            return radial * (-.80f + .22f * std::sin(phase)) + tangent * .55f * std::sin(phase + sign * .8f);
        case 2:
            return radial * (.15f + .85f * std::sin(lead)) + tangent * .45f * std::cos(lead * .7f);
        case 3:
            return {.95f * std::sin(phase), 0, .40f * std::cos(phase * .7f) + .15f * swing};
        case 4:
            return {sign * .95f * std::sin(phase), 0, .45f * std::cos(phase + angle * .5f)};
        case 5:
            return {std::cos(phase + angle * .45f) * .98f, 0, std::sin(phase + angle * .45f) * .98f};
        case 6:
            return radial * (.95f * std::cos(phase)) + tangent * .55f * std::sin(phase);
        case 7:
            return radial * (-.65f) + tangent * (.80f * std::sin(phase + sign * 1.1f));
        default:
            return {std::cos(phase * .7f + angle) * 1.02f, 0, std::sin(phase * .7f + angle) * 1.02f};
    }
}

unsigned formationFor(const QString& pattern, unsigned automatic) {
    if (pattern == "auto")
        return automatic;
    const std::array<const char*, 9> names{"fan",   "arches",  "wave",  "sweep", "duet",
                                           "chase", "blossom", "weave", "orbit"};
    for (unsigned i = 0; i < names.size(); ++i) {
        if (pattern == names[i])
            return i;
    }
    return 0;
}

}  // namespace

struct FountainRenderer::Impl {
    RefCntAutoPtr<IRenderDevice> device;
    RefCntAutoPtr<IDeviceContext> context;
    RefCntAutoPtr<IBuffer> constants, instances;
    RefCntAutoPtr<ITexture> reflection, reflectionDepth;
    std::array<RefCntAutoPtr<IPipelineState>, 7> pipelines;
    std::array<RefCntAutoPtr<IShaderResourceBinding>, 7> bindings;
    FrameConstants frame{};
    std::array<std::array<Launch, kHistory>, kNozzles> history{};
    std::array<InstanceData, kParticles> particles{};
    std::array<float, 63> target{}, envelope{};
    beatmachine::AudioMotion audio;
    double audioClock = 0, lastAudioClock = -1, lastMusicalActivity = -10;
    uint64_t observedBeat = 0;
    float beatPulse = 0, musicPresence = 0, rhythmStrength = 1.2f;
    unsigned sampleRate = 48000;
    std::array<double, kNozzles> emission{};
    std::vector<InstanceData> streams, drops;
    unsigned width, height, reflectionWidth, reflectionHeight;
    unsigned historyHead = 0, nextParticle = 0, sequence = 0;
    double lastTime = -1, historyTime = 0, audioTime = -10;
    float gain = 1.8f, density = 1, dropRadius = .012f;
    bool light = false, colored = true;
    bool choreography = true, randomChoreography = true, beatSync = true, groupColors = true;
    QString pattern = "auto", cameraMode = "orbit";
    float choreographySpeed = 1, direction = 0, spread = 1, jetHeight = 1, jetSize = 1, nozzleSize = 1;
    float cameraSpeed = 1, cameraMotion = 1, cameraPhase = 0, actualYaw = .4f, actualPitch = .48f,
          actualDistance = 3.7f;
    double lastCameraTime = -1, manualUntil = -1;
    std::array<float3, 3> groupTints{{{.26f, .73f, 1}, {.64f, .45f, 1}, {.22f, .9f, .78f}}};
    unsigned choreographySeed = QRandomGenerator::global()->generate();
    fountains::Choreographer central{fountains::Kind::Blossom, choreographySeed};
    fountains::Choreographer arches{fountains::Kind::Fan, choreographySeed ^ 0x192467u};
    fountains::Choreographer outer{fountains::Kind::ChaseWide, choreographySeed ^ 0x3a7124u};
    fountains::PhraseClock phrase;
    unsigned formation = 6, previousFormation = 6;
    double formationStart = -1;
    float3 tint{.16f, .66f, 1};
    std::uint64_t uploaded = 0;

    Impl(IRenderDevice* graphics, IDeviceContext* immediate, unsigned w, unsigned h);
    void pipeline(unsigned index, const char* vertex, const char* pixel, bool instanced, bool transparent);
    void update(double seconds, double realSeconds);
    Launch launch(unsigned nozzle) const;
    Launch previous(unsigned nozzle, float age) const;
    void emitDrops(unsigned nozzle, double seconds);
    void upload(const std::vector<InstanceData>& data);
    void draw(unsigned pipeline, unsigned vertices, unsigned count);
    void batch(unsigned pipeline, unsigned vertices, const std::vector<InstanceData>& data);
    void uniforms();
    void advanceChoreography();
};

FountainRenderer::Impl::Impl(IRenderDevice* graphics, IDeviceContext* immediate, unsigned w, unsigned h)
    : device(graphics),
      context(immediate),
      width(w),
      height(h),
      reflectionWidth(std::clamp(w / 2, 64u, 512u)),
      reflectionHeight(std::clamp(h / 2, 64u, 512u)) {
    streams.reserve(kNozzles * kSegments);
    drops.reserve(kParticles);
    BufferDesc buffer;
    buffer.Name = "Fountain frame constants";
    buffer.Size = sizeof(FrameConstants);
    buffer.Usage = USAGE_DYNAMIC;
    buffer.BindFlags = BIND_UNIFORM_BUFFER;
    buffer.CPUAccessFlags = CPU_ACCESS_WRITE;
    device->CreateBuffer(buffer, nullptr, &constants);
    buffer.Name = "Fountain retained instance upload";
    buffer.Size = kParticles * sizeof(InstanceData);
    buffer.BindFlags = BIND_VERTEX_BUFFER;
    device->CreateBuffer(buffer, nullptr, &instances);
    require(constants && instances, "Fountain buffer allocation failed");
    TextureDesc texture;
    texture.Name = "Fountain planar reflection";
    texture.Type = RESOURCE_DIM_TEX_2D;
    texture.Width = reflectionWidth;
    texture.Height = reflectionHeight;
    texture.Format = TEX_FORMAT_BGRA8_UNORM;
    texture.BindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
    device->CreateTexture(texture, nullptr, &reflection);
    texture.Name = "Fountain reflection depth";
    texture.Format = TEX_FORMAT_D32_FLOAT;
    texture.BindFlags = BIND_DEPTH_STENCIL;
    device->CreateTexture(texture, nullptr, &reflectionDepth);
    require(reflection && reflectionDepth, "Fountain reflection allocation failed");
    pipeline(0, "basinVS", "basinPS", false, false);
    pipeline(1, "waterVS", "waterPS", false, false);
    pipeline(2, "tubeVS", "tubePS", true, true);
    pipeline(3, "dropVS", "dropPS", true, true);
    pipeline(4, "haloVS", "haloPS", false, true);
    pipeline(5, "tubeVS", "tubePS", true, true);
    pipeline(6, "dropVS", "dropPS", true, true);
}

void FountainRenderer::Impl::pipeline(unsigned index, const char* vertex, const char* pixel, bool instanced,
                                      bool transparent) {
    ShaderCreateInfo source;
    source.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    source.ShaderCompiler = SHADER_COMPILER_FXC;
    source.HLSLVersion = {5, 0};
    source.Desc.UseCombinedTextureSamplers = true;
    source.Source = fountainShaderSource();
    source.Desc.Name = vertex;
    source.Desc.ShaderType = SHADER_TYPE_VERTEX;
    source.EntryPoint = vertex;
    RefCntAutoPtr<IShader> vs, ps;
    RefCntAutoPtr<IDataBlob> errors;
    device->CreateShader(source, &vs, &errors);
    if (!vs) {
        const auto* message = errors ? static_cast<const char*>(errors->GetConstDataPtr()) : "No compiler output";
        throw std::runtime_error(std::string(vertex) + ": " + std::string(message, strnlen_s(message, 4096)));
    }
    source.Desc.Name = pixel;
    source.Desc.ShaderType = SHADER_TYPE_PIXEL;
    source.EntryPoint = pixel;
    errors.Release();
    device->CreateShader(source, &ps, &errors);
    if (!ps) {
        const auto* message = errors ? static_cast<const char*>(errors->GetConstDataPtr()) : "No compiler output";
        throw std::runtime_error(std::string(pixel) + ": " + std::string(message, strnlen_s(message, 4096)));
    }
    GraphicsPipelineStateCreateInfo info;
    info.PSODesc.Name = vertex;
    info.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    info.pVS = vs;
    info.pPS = ps;
    auto& graphics = info.GraphicsPipeline;
    graphics.NumRenderTargets = 1;
    graphics.RTVFormats[0] = TEX_FORMAT_BGRA8_UNORM;
    graphics.DSVFormat = TEX_FORMAT_D32_FLOAT;
    graphics.SmplDesc.Count = index >= 5 ? 1 : 4;
    graphics.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    graphics.RasterizerDesc.CullMode = CULL_MODE_NONE;
    graphics.DepthStencilDesc.DepthEnable = true;
    graphics.DepthStencilDesc.DepthWriteEnable = index != 3 && index != 4 && index != 6;
    graphics.DepthStencilDesc.DepthFunc = COMPARISON_FUNC_LESS_EQUAL;
    auto& blend = graphics.BlendDesc.RenderTargets[0];
    blend.BlendEnable = transparent;
    blend.SrcBlend = BLEND_FACTOR_ONE;
    blend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    blend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    blend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    std::array<LayoutElement, 4> layout;
    for (unsigned i = 0; i < layout.size(); ++i) {
        layout[i] = LayoutElement{i, 0, 4, VT_FLOAT32, false};
        layout[i].Frequency = INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
        layout[i].InstanceDataStepRate = 1;
    }
    if (instanced) {
        graphics.InputLayout.LayoutElements = layout.data();
        graphics.InputLayout.NumElements = unsigned(layout.size());
    }
    SamplerDesc sampler;
    sampler.MinFilter = sampler.MagFilter = sampler.MipFilter = FILTER_TYPE_LINEAR;
    sampler.AddressU = sampler.AddressV = TEXTURE_ADDRESS_CLAMP;
    const ImmutableSamplerDesc immutable{SHADER_TYPE_PIXEL, "reflectionImage", sampler};
    if (index == 1) {
        info.PSODesc.ResourceLayout.ImmutableSamplers = &immutable;
        info.PSODesc.ResourceLayout.NumImmutableSamplers = 1;
    }
    device->CreateGraphicsPipelineState(info, &pipelines[index]);
    require(pipelines[index] != nullptr, "Fountain pipeline creation failed");
    for (auto stage : {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL}) {
        auto* variable = pipelines[index]->GetStaticVariableByName(stage, "FountainFrame");
        require(variable || stage == SHADER_TYPE_PIXEL, "Fountain vertex frame binding was not reflected");
        if (variable) {
            variable->Set(constants);
        }
    }
    if (index == 1) {
        auto* image = pipelines[index]->GetStaticVariableByName(SHADER_TYPE_PIXEL, "reflectionImage");
        require(image != nullptr, "Fountain reflection binding was not reflected");
        image->Set(reflection->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
    }
    pipelines[index]->CreateShaderResourceBinding(&bindings[index], true);
    require(bindings[index] != nullptr, "Fountain resource binding failed");
}

void FountainRenderer::Impl::advanceChoreography() {
    const double beats = phrase.phase();
    central.advance(beats, randomChoreography);
    arches.advance(beats, randomChoreography);
    outer.advance(beats, randomChoreography);
    const auto next = formationFor(pattern, randomChoreography ? central.pattern() % 8 : 6);
    if (next != formation) {
        previousFormation = formation;
        formation = next;
        formationStart = audioClock;
    }
}

Launch FountainRenderer::Impl::launch(unsigned nozzle) const {
    using fountains::Kind;
    const unsigned group = nozzle < 3 ? 0 : nozzle < 11 ? 1 : 2;
    const unsigned index = group == 0 ? nozzle : group == 1 ? nozzle - 3 : nozzle - 11;
    auto pose = group == 0 ? central.pose(index) : group == 1 ? arches.pose(index) : outer.pose(index);
    auto kind = group == 0 ? Kind::Blossom : group == 1 ? Kind::Fan : Kind::ChaseWide;
    if (pattern != "auto") {
        if (pattern == "fan")
            kind = Kind::Fan;
        else if (pattern == "arches")
            kind = Kind::Arches;
        else if (pattern == "wave")
            kind = Kind::Wave;
        else if (pattern == "sweep")
            kind = Kind::Sweep;
        else if (pattern == "duet")
            kind = Kind::Duet;
        else if (pattern == "chase")
            kind = Kind::Chase;
        else if (pattern == "blossom")
            kind = Kind::Blossom;
        else if (pattern == "weave")
            kind = Kind::Weave;
        else
            kind = Kind::Orbit;
        pose = fountains::nozzlePose(kind, index % fountains::nozzleCount(kind), phrase.phase(), true);
    }
    const float normalizedHeight = std::clamp(float((pose.height - 32) / 118), 0.f, 1.f);
    const float swing = std::clamp(float((pose.target - pose.source) / fountains::sceneWidth(kind) * 2.5), -1.f, 1.f);
    const float baseAngle = 2 * kPi * index / (group == 0 ? 3 : group == 1 ? 8 : 16);
    const float manual = direction * kPi / 180;
    const float3 radial{std::cos(baseAngle), 0, std::sin(baseAngle)};
    Launch result;
    result.position = radial * (group == 0 ? .12f : group == 1 ? .91f : 1.16f);
    result.position.y = .175f;
    const auto& signal = audio.signal();
    const float bass = float(signal.bass);
    const float band = envelope[(nozzle * 2 + 7) % 63];
    const float groupLevel = group == 0 ? bass : group == 1 ? float(signal.middle) : float(signal.high);
    const float ambient = group == 0   ? .65f + 1.35f * normalizedHeight
                          : group == 1 ? .36f + .7f * normalizedHeight
                                       : .08f + .42f * normalizedHeight;
    const float musical = group == 0 ? .22f + .90f * normalizedHeight + .75f * bass + .60f * beatPulse
                          : group == 1
                              ? .14f + .60f * normalizedHeight + .45f * groupLevel + .28f * beatPulse
                              : .05f + .30f * normalizedHeight + .24f * std::max(groupLevel, band) + .14f * beatPulse;
    const float peak = std::clamp((ambient + (musical - ambient) * musicPresence) * jetHeight, group == 0 ? .30f : .05f,
                                  group == 0   ? 2.25f
                                  : group == 1 ? 1.18f
                                               : .62f);
    const float phase = float(phrase.phase()) * kPi / 4;
    const float blend = float(std::clamp((audioClock - formationStart) / .85, 0., 1.));
    auto landing = lerp(formationLanding(previousFormation, group, index, phase, swing, normalizedHeight),
                        formationLanding(formation, group, index, phase, swing, normalizedHeight),
                        blend * blend * (3 - 2 * blend));
    landing *= spread;
    landing = {landing.x * std::cos(manual) - landing.z * std::sin(manual), 0,
               landing.x * std::sin(manual) + landing.z * std::cos(manual)};
    const float radius = length(landing);
    if (radius > 1.13f)
        landing *= 1.13f / radius;
    result.velocity.y = std::sqrt(2 * kGravity * peak);
    const float duration = flight(result);
    result.velocity.x = (landing.x - result.position.x) / duration;
    result.velocity.z = (landing.z - result.position.z) / duration;
    result.radius = (group == 0 ? .016f : group == 1 ? .0105f : .009f) * jetSize * (1 + .25f * beatPulse);
    result.color = groupColors ? groupTints[group] : tint;
    if (colored) {
        const float colorPhase = float(phrase.phase() / 16) * 2 * kPi + baseAngle;
        const float3 cycle{.5f + .5f * std::sin(colorPhase), .5f + .5f * std::sin(colorPhase + 2.1f),
                           .5f + .5f * std::sin(colorPhase + 4.2f)};
        result.color = lerp(result.color, cycle, .35f);
        result.color *= 1 + .35f * band;
    }
    return result;
}

Launch FountainRenderer::Impl::previous(unsigned nozzle, float age) const {
    const float samples = std::clamp(age * 60, 0.f, float(kHistory - 2));
    const unsigned whole = unsigned(samples);
    const auto& first = history[nozzle][(historyHead + kHistory - whole) % kHistory];
    const auto& second = history[nozzle][(historyHead + kHistory - whole - 1) % kHistory];
    const float mix = samples - whole;
    return {lerp(first.position, second.position, mix), lerp(first.velocity, second.velocity, mix),
            lerp(first.color, second.color, mix), first.radius + (second.radius - first.radius) * mix};
}

void FountainRenderer::Impl::emitDrops(unsigned nozzle, double seconds) {
    auto source = history[nozzle][historyHead];
    const float r = random(++sequence), angle = random(sequence + 1741) * 2 * kPi;
    source.velocity += float3{std::cos(angle) * .08f, (r - .5f) * .12f, std::sin(angle) * .08f};
    const float life = flight(source);
    particles[nextParticle++ % kParticles] = {float4{source.position, float(seconds)},
                                              float4{source.velocity, dropRadius * (.6f + r * .7f)},
                                              float4{source.color, .94f},
                                              {life, 0, 0, 0}};
    // Splash droplets are emitted at the analytically computed landing, retaining
    // their own launch velocity; later nozzle movements never rotate them.
    if (sequence % 3 == 0) {
        auto landing = position(source, life);
        landing.y = kWater + .005f;
        const float speed = .3f + r * .5f;
        const float3 velocity{std::cos(angle) * .25f, speed, std::sin(angle) * .25f};
        const float splashLife = 2 * speed / kGravity;
        particles[nextParticle++ % kParticles] = {float4{landing, float(seconds) + life},
                                                  float4{velocity, dropRadius * .65f},
                                                  float4{source.color, .72f},
                                                  {splashLife, 0, 0, 0}};
    }
}

void FountainRenderer::Impl::update(double seconds, double realSeconds) {
    const double delta = lastAudioClock < 0 ? 1. / 60 : std::clamp(realSeconds - lastAudioClock, 0., .1);
    lastAudioClock = realSeconds;
    audioClock += delta;
    const bool stale = realSeconds - audioTime > .3;
    audio.advance(delta, stale, gain);
    const auto& signal = audio.signal();
    for (unsigned i = 0; i < envelope.size(); ++i) {
        const float desired = stale ? 0 : fountains::spectrumResponse(target[i], gain);
        const double response = desired > envelope[i] ? .012 : .10;
        envelope[i] += (desired - envelope[i]) * float(1 - std::exp(-delta / response));
    }
    beatPulse *= float(std::exp(-delta / .10));
    phrase.advance(delta, choreography ? choreographySpeed : 0, beatSync && choreography);
    if (signal.beat != observedBeat) {
        observedBeat = signal.beat;
        if (beatSync && !stale) {
            beatPulse = std::clamp(float(signal.strength) * rhythmStrength, 0.f, 1.6f);
            phrase.beat(audioClock);
        }
    }
    if (!stale && audio.active()) {
        lastMusicalActivity = realSeconds;
    }
    const float desiredPresence = !stale && realSeconds - lastMusicalActivity < 1.2 ? 1.f : 0.f;
    musicPresence += (desiredPresence - musicPresence) *
                     float(1 - std::exp(-delta / (desiredPresence > musicPresence ? .035 : .35)));
    advanceChoreography();
    if (lastTime < 0 || seconds < lastTime || seconds - lastTime > .3) {
        historyTime = seconds;
        for (unsigned j = 0; j < kNozzles; ++j) {
            for (unsigned i = 0; i < kHistory; ++i) {
                history[j][(historyHead + kHistory - i) % kHistory] = launch(j);
            }
        }
        if (lastTime < 0) {
            for (unsigned i = 0; i < 120; ++i) {
                for (unsigned j = 0; j < kNozzles; ++j) {
                    if (i % (j < 3 ? 1 : 2) == 0) {
                        emitDrops(j, seconds - i / 60.);
                    }
                }
            }
        }
    }
    while (historyTime + 1. / 60 <= seconds) {
        historyTime += 1. / 60;
        const unsigned previousHead = historyHead;
        historyHead = (historyHead + 1) % kHistory;
        for (unsigned j = 0; j < kNozzles; ++j) {
            auto next = launch(j);
            const auto& before = history[j][previousHead];
            const float verticalBlend =
                1 - std::exp(-1.f / (60 * (next.velocity.y > before.velocity.y ? .025f : .075f)));
            const float vertical = before.velocity.y + (next.velocity.y - before.velocity.y) * verticalBlend;
            next.velocity = lerp(before.velocity, next.velocity, .16f);
            next.velocity.y = vertical;
            const float duration = flight(next);
            auto landing = position(next, duration);
            landing.y = 0;
            const float reach = length(landing);
            if (reach > 1.2f) {
                landing *= 1.2f / reach;
                next.velocity.x = (landing.x - next.position.x) / duration;
                next.velocity.z = (landing.z - next.position.z) / duration;
            }
            next.radius = before.radius + (next.radius - before.radius) * verticalBlend;
            history[j][historyHead] = next;
            const float accent = 1 + .45f * envelope[(j * 2 + 7) % 63] + .9f * beatPulse;
            emission[j] += (j < 3 ? 140 : j < 11 ? 80 : 40) * density * accent / 60.;
            while (emission[j] >= 1) {
                emitDrops(j, historyTime);
                emission[j] -= 1;
            }
        }
    }
    lastTime = seconds;
    streams.clear();
    drops.clear();
    for (unsigned j = 0; j < kNozzles; ++j) {
        const auto& current = history[j][historyHead];
        frame.nozzles[j] = float4{current.position, nozzleSize};
        frame.directions[j] = float4{normalize(current.velocity), 0};
        frame.colors[j] = float4{current.color, 1};
        const float duration = flight(current) * (j < 3 ? .60f : .94f);
        for (unsigned i = 0; i < kSegments; ++i) {
            const float a = duration * i / kSegments, b = duration * (i + 1) / kSegments;
            const auto first = previous(j, a), second = previous(j, b);
            auto p0 = position(first, a), p1 = position(second, b);
            if (p0.y < kWater || p1.y < kWater) {
                continue;
            }
            const float taper = 1 - .52f * i / kSegments;
            streams.push_back({float4{p0, first.radius * taper},
                               float4{p1, 1},
                               float4{first.color, .88f},
                               {second.radius * taper, a, 0, 0}});
        }
    }
    for (const auto& particle : particles) {
        const float age = float(seconds) - particle.first.w;
        if (age >= 0 && age < particle.extra.x) {
            drops.push_back(particle);
        }
    }
}

void FountainRenderer::Impl::uniforms() {
    MapHelper<FrameConstants> mapped(context, constants, MAP_WRITE, MAP_FLAG_DISCARD);
    *mapped = frame;
    uploaded += sizeof(frame);
}

void FountainRenderer::Impl::upload(const std::vector<InstanceData>& data) {
    require(data.size() <= kParticles, "Fountain instance budget exceeded");
    MapHelper<InstanceData> mapped(context, instances, MAP_WRITE, MAP_FLAG_DISCARD);
    std::memcpy(mapped, data.data(), data.size() * sizeof(InstanceData));
    uploaded += data.size() * sizeof(InstanceData);
    IBuffer* buffer = instances;
    const Uint64 offset = 0;
    context->SetVertexBuffers(0, 1, &buffer, &offset, RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                              SET_VERTEX_BUFFERS_FLAG_RESET);
}

void FountainRenderer::Impl::draw(unsigned index, unsigned vertices, unsigned count) {
    context->SetPipelineState(pipelines[index]);
    context->CommitShaderResources(bindings[index], RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs draw;
    draw.NumVertices = vertices;
    draw.NumInstances = count;
    draw.Flags = DRAW_FLAG_VERIFY_ALL;
    context->Draw(draw);
}

void FountainRenderer::Impl::batch(unsigned index, unsigned vertices, const std::vector<InstanceData>& data) {
    if (!data.empty()) {
        upload(data);
        draw(index, vertices, unsigned(data.size()));
    }
}

FountainRenderer::FountainRenderer(IRenderDevice* device, IDeviceContext* context, unsigned width, unsigned height)
    : impl_(std::make_unique<Impl>(device, context, width, height)) {}

FountainRenderer::~FountainRenderer() = default;

void FountainRenderer::command(const QJsonObject& command) {
    const auto bytes = QJsonDocument(command).toJson(QJsonDocument::Compact);
    const auto checked = parseWorldCommand(bytes.constData(), unsigned(bytes.size()));
    require(checked.value("type") == "fountain", "This effect requires a fountain command");
    const auto bands = checked.value("bands").toArray();
    for (unsigned i = 0; i < impl_->target.size(); ++i) {
        impl_->target[i] = float(bands[int(i)].toDouble());
    }
    impl_->sampleRate = unsigned(checked.value("sample_rate").toInt(48000));
    impl_->audio.feed(impl_->target, impl_->sampleRate);
    impl_->audioTime = std::max(0., impl_->lastAudioClock);
    impl_->rhythmStrength = float(checked.value("rhythm_strength").toDouble(1.2));
    impl_->gain = float(checked.value("gain").toDouble(1.8));
    impl_->density = float(checked.value("density").toDouble(1));
    impl_->dropRadius = float(checked.value("radius").toDouble(.012));
    impl_->colored = checked.value("colored").toBool(true);
    impl_->light = checked.value("light").toBool(false);
    impl_->choreography = checked.value("choreography").toBool(true);
    impl_->randomChoreography = checked.value("random_choreography").toBool(true);
    impl_->beatSync = checked.value("beat_sync").toBool(true);
    impl_->groupColors = checked.value("group_colors").toBool(true);
    impl_->pattern = checked.value("pattern").toString("auto");
    impl_->direction = float(checked.value("direction").toDouble(0));
    impl_->spread = float(checked.value("spread").toDouble(1));
    impl_->jetHeight = float(checked.value("jet_height").toDouble(1));
    impl_->jetSize = float(checked.value("jet_size").toDouble(1));
    impl_->nozzleSize = float(checked.value("nozzle_size").toDouble(1));
    impl_->choreographySpeed = float(checked.value("choreography_speed").toDouble(1));
    impl_->cameraMode = checked.value("camera_mode").toString("orbit");
    impl_->cameraSpeed = float(checked.value("camera_speed").toDouble(1));
    impl_->cameraMotion = float(checked.value("camera_motion").toDouble(1));
    const std::array<const char*, 3> keys{"center_color", "arch_color", "outer_color"};
    for (unsigned i = 0; i < keys.size(); ++i) {
        const auto components = checked.value(keys[i]).toArray();
        if (components.size() == 3)
            impl_->groupTints[i] = {float(components[0].toDouble()), float(components[1].toDouble()),
                                    float(components[2].toDouble())};
    }
    const auto tint = checked.value("color").toArray();
    if (tint.size() == 3) {
        impl_->tint = {float(tint[0].toDouble()), float(tint[1].toDouble()), float(tint[2].toDouble())};
    }
}

void FountainRenderer::render(ITextureView* color, ITextureView* depth, double seconds, double cameraSeconds, float yaw,
                              float pitch, float distance) {
    auto& p = *impl_;
    p.uploaded = 0;
    p.update(seconds, cameraSeconds);
    const double cameraDelta = p.lastCameraTime < 0 ? 0 : std::clamp(cameraSeconds - p.lastCameraTime, 0., .12);
    p.lastCameraTime = cameraSeconds;
    if (p.cameraMode != "fixed" && cameraSeconds >= p.manualUntil) {
        p.cameraPhase += float(cameraDelta) * p.cameraSpeed * .13f;
        const float ease = float(std::clamp((cameraSeconds - p.manualUntil) / 1.5, 0., 1.));
        const float blend = ease * ease * (3 - 2 * ease);
        yaw += (p.cameraMode == "cinematic" ? .8f * std::sin(p.cameraPhase) : p.cameraPhase) * blend;
        pitch += std::sin(p.cameraPhase * 1.1f) * .16f * p.cameraMotion * blend;
        const float nearDistance = std::max(3.7f, distance * .88f);
        const float farDistance = std::min(8.f, distance * 1.22f);
        const float span = farDistance - nearDistance;
        if (span > .001f) {
            const float initial = std::acos(std::clamp(1 - 2 * (distance - nearDistance) / span, -1.f, 1.f));
            const float dolly = nearDistance + span * .5f * (1 - std::cos(initial + p.cameraPhase * 1.2f));
            distance += (dolly - distance) * p.cameraMotion * blend;
        }
    }
    distance = std::clamp(distance, 3.7f, 8.f);
    p.actualYaw = yaw;
    p.actualPitch = std::clamp(pitch, .15f, 1.1f);
    p.actualDistance = distance;
    const float aspect = float(p.width) / p.height;
    const float fitted = distance / std::min(1.f, aspect);
    pitch = std::clamp(pitch, .15f, 1.1f);
    const float3 target{0, .96f, 0};
    const float3 eye =
        target + float3{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)} * fitted;
    const auto view = XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1),
                                       XMVectorSet(target.x, target.y, target.z, 1), XMVectorSet(0, 1, 0, 0));
    const auto projection = XMMatrixPerspectiveFovRH(XM_PI / 4, aspect, .05f, 40);
    // HLSL reads the DirectX row-vector matrix as column-major and multiplies
    // column vectors, matching the existing hardware probe's matrix contract.
    XMStoreFloat4x4(&p.frame.viewProjection, view * projection);
    const auto inverse = XMMatrixInverse(nullptr, view);
    XMFLOAT3 right, up;
    XMStoreFloat3(&right, inverse.r[0]);
    XMStoreFloat3(&up, inverse.r[1]);
    p.frame.right = {right.x, right.y, right.z, 0};
    p.frame.up = {up.x, up.y, up.z, 0};
    p.frame.eyeTime = float4{eye, float(seconds)};
    p.frame.parameters = {p.light ? 1.f : 0.f, p.colored ? 1.f : 0.f, 1, 0};
    p.frame.viewport = {float(p.width), float(p.height), 0, 0};
    p.frame.tint = float4{p.tint, 1};
    p.frame.rhythm = {p.beatPulse, float(p.audio.signal().bass), float(p.audio.signal().middle),
                      float(p.audio.signal().high)};
    const auto depthOf = [&](const InstanceData& instance, bool droplet) {
        float3 point = float3{instance.first.x, instance.first.y, instance.first.z};
        if (droplet) {
            const float age = std::max(0.f, float(seconds) - instance.first.w);
            point += float3{instance.second.x, instance.second.y, instance.second.z} * age -
                     float3{0, .5f * kGravity * age * age, 0};
        }
        return dot(point - eye, point - eye);
    };
    std::sort(p.streams.begin(), p.streams.end(), [&](const auto& a, const auto& b) {
        return depthOf(a, false) > depthOf(b, false);
    });
    std::sort(p.drops.begin(), p.drops.end(), [&](const auto& a, const auto& b) {
        return depthOf(a, true) > depthOf(b, true);
    });
    auto* reflection = p.reflection->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    auto* reflectionDepth = p.reflectionDepth->GetDefaultView(TEXTURE_VIEW_DEPTH_STENCIL);
    p.context->SetRenderTargets(1, &reflection, reflectionDepth, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const float clear[4]{};
    p.context->ClearRenderTarget(reflection, clear, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    p.context->ClearDepthStencil(reflectionDepth, CLEAR_DEPTH_FLAG, 1, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    Viewport viewport{p.reflectionWidth, p.reflectionHeight};
    p.context->SetViewports(1, &viewport, p.reflectionWidth, p.reflectionHeight);
    p.uniforms();
    p.batch(5, 48, p.streams);
    p.batch(6, 6, p.drops);
    p.context->SetRenderTargets(1, &color, depth, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    p.context->ClearRenderTarget(color, clear, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    p.context->ClearDepthStencil(depth, CLEAR_DEPTH_FLAG, 1, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    viewport = Viewport{p.width, p.height};
    p.context->SetViewports(1, &viewport, p.width, p.height);
    p.frame.parameters.z = 0;
    p.uniforms();
    p.draw(0, 160 * 6, 4);
    // Nozzle cylinders use the same pipeline with their own angular resolution.
    p.context->SetPipelineState(p.pipelines[0]);
    DrawAttribs nozzles;
    nozzles.NumVertices = 24 * 6;
    nozzles.NumInstances = kNozzles;
    nozzles.FirstInstanceLocation = 4;
    nozzles.Flags = DRAW_FLAG_VERIFY_ALL;
    p.context->Draw(nozzles);
    p.draw(1, 160 * 3, 1);
    p.draw(4, 6, kNozzles);
    p.batch(2, 48, p.streams);
    p.batch(3, 6, p.drops);
}

QJsonObject FountainRenderer::information() const {
    QJsonArray directions;
    for (unsigned i = 0; i < kNozzles; ++i) {
        const auto velocity = normalize(impl_->history[i][impl_->historyHead].velocity);
        directions.append(QJsonArray{velocity.x, velocity.y, velocity.z});
    }

    return {{"nozzleDirections", directions},
            {"formation", int(impl_->formation)},
            {"choreography", impl_->choreography},
            {"nozzles", int(kNozzles)},
            {"particles", int(impl_->drops.size())},
            {"particleCapacity", int(kParticles)},
            {"streamSegments", int(impl_->streams.size())},
            {"uploadBytes", QString::number(impl_->uploaded)},
            {"planarReflection", true},
            {"pattern", impl_->pattern},
            {"phrasePattern", int(impl_->arches.pattern())},
            {"choreographyChanges", double(impl_->arches.changes())},
            {"cameraMode", impl_->cameraMode},
            {"cameraYaw", impl_->actualYaw},
            {"cameraPitch", impl_->actualPitch},
            {"cameraDistance", impl_->actualDistance},
            {"musicLevel", *std::max_element(impl_->envelope.begin(), impl_->envelope.end())},
            {"beatCount", double(impl_->observedBeat)},
            {"beatPulse", impl_->beatPulse},
            {"bass", impl_->audio.signal().bass},
            {"middle", impl_->audio.signal().middle},
            {"high", impl_->audio.signal().high},
            {"musicPresence", impl_->musicPresence},
            {"rawPeak", *std::max_element(impl_->target.begin(), impl_->target.end())},
            {"centralHeight", std::pow(impl_->history[0][impl_->historyHead].velocity.y, 2) / (2 * kGravity)}};
}

std::array<float, 3> FountainRenderer::beginManualCamera() {
    impl_->manualUntil = std::max(0., impl_->lastCameraTime) + 4;
    impl_->cameraPhase = 0;
    return {impl_->actualYaw, impl_->actualPitch, impl_->actualDistance};
}

std::uint64_t FountainRenderer::gpuBytes() const {
    return sizeof(FrameConstants) + kParticles * sizeof(InstanceData) +
           std::uint64_t(impl_->reflectionWidth) * impl_->reflectionHeight * 8;
}
}  // namespace cd::scene3d
