#include "plugins/scene3d-fountain/Instance.h"

#include <sdk/Canvas.h>
#include <sdk/Environment.h>
#include <sdk/WindowsFonts.h>
#include <sdk/cpp/Scene3D.h>
#include <sdk/cpp/Scene3DWorld.h>
#include <sdk/cpp/Services.h>
#include <sdk/services/Interaction.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

namespace cd::fountain3d {
namespace {
constexpr std::array<const char*, 32> kKeys{"playing",
                                            "music_reactive",
                                            "colored_lights",
                                            "gain",
                                            "density",
                                            "radius",
                                            "speed",
                                            "fps",
                                            "theme",
                                            "color",
                                            "interactive",
                                            "yaw",
                                            "pitch",
                                            "distance",
                                            "pattern",
                                            "choreography",
                                            "random_choreography",
                                            "choreography_speed",
                                            "beat_sync",
                                            "direction",
                                            "spread",
                                            "jet_height",
                                            "jet_size",
                                            "nozzle_size",
                                            "center_color",
                                            "arch_color",
                                            "outer_color",
                                            "group_colors",
                                            "camera_mode",
                                            "camera_speed",
                                            "camera_motion",
                                            "scene_drag"};
}

struct Instance::Impl {
    CdCreateContext create;
    cdsdk::Scene3D scene;
    cdsdk::Scene3DWorld world;
    cdsdk::Canvas canvas;
    cdsdk::Environment environment;
    unsigned sampleRate = 48000, traceRemaining = 0;
    uint64_t audioPackets = 0, traceAt = 0;
    uint32_t audioStatus = CD_DATA_LOADING;
    float rawPeak = 0;
    CdInteractionApi interaction{};
    std::array<float, 63> bands{};
    double width = 320, height = 400;
    uint64_t epoch = 0;
    bool paused = false, pending = true, captured = false;
    cdsdk::AudioWatch watch;
    cdsdk::AudioStatusWatch status;

    explicit Impl(const CdCreateContext& context) : create(context), scene(context), world(context) {
        canvas.bindGpu(context);
        environment.bind(context);
        std::array<char, 4> flag{};
        size_t size = 0;
        if (getenv_s(&size, flag.data(), flag.size(), "CD_FOUNTAIN3D_AUDIO_TRACE") == 0 && size == 2 &&
            flag[0] == '1') {
            traceRemaining = 12;
        }
        if (context.host && context.host->struct_size >= sizeof(CdServiceHostApi)) {
            const auto* host = reinterpret_cast<const CdServiceHostApi*>(context.host);
            if (host->query_service &&
                host->query_service(context.host_context, CD_SERVICE_INTERACTION, 1, &interaction,
                                    sizeof(interaction)) == CD_OK &&
                interaction.enable) {
                interaction.enable(context.host_context, 1);
            }
        }
    }
};

Instance::Instance(const CdCreateContext& context)
    : settings{{"playing", CD_SETTING_TOGGLE, 1},
               {"music_reactive", CD_SETTING_TOGGLE, 1},
               {"colored_lights", CD_SETTING_TOGGLE, 1},
               {"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
               {"density", CD_SETTING_NUMBER, 0, 1, {}, .5, 1.5},
               {"radius", CD_SETTING_NUMBER, 0, .012, {}, .004, .025},
               {"speed", CD_SETTING_NUMBER, 0, 1, {}, .25, 1.5},
               {"fps", CD_SETTING_CHOICE, 0, 0, "30", 0, 0, {"30", "60"}},
               {"theme", CD_SETTING_CHOICE, 0, 0, "color", 0, 0, {"color", "light", "dark"}},
               {"color", CD_SETTING_COLOR, 0x39C0FFFF},
               {"interactive", CD_SETTING_TOGGLE, 1},
               {"yaw", CD_SETTING_NUMBER, 0, .4, {}, -1000, 1000},
               {"pitch", CD_SETTING_NUMBER, 0, .48, {}, .15, 1.1},
               {"distance", CD_SETTING_NUMBER, 0, 3.7, {}, 3.7, 8}},
      impl_(std::make_unique<Impl>(context)) {
    settings.define({{"pattern",
                      CD_SETTING_CHOICE,
                      0,
                      0,
                      "auto",
                      0,
                      0,
                      {"auto", "fan", "arches", "wave", "sweep", "duet", "chase", "blossom", "weave", "orbit"}},
                     {"choreography", CD_SETTING_TOGGLE, 1},
                     {"random_choreography", CD_SETTING_TOGGLE, 1},
                     {"choreography_speed", CD_SETTING_NUMBER, 0, 1, {}, .5, 2},
                     {"beat_sync", CD_SETTING_TOGGLE, 1},
                     {"direction", CD_SETTING_NUMBER, 0, 0, {}, -180, 180},
                     {"spread", CD_SETTING_NUMBER, 0, 1, {}, .25, 1.5},
                     {"jet_height", CD_SETTING_NUMBER, 0, 1, {}, .5, 1.3},
                     {"jet_size", CD_SETTING_NUMBER, 0, 1, {}, .5, 2},
                     {"nozzle_size", CD_SETTING_NUMBER, 0, 1, {}, .5, 1.5},
                     {"center_color", CD_SETTING_COLOR, 0x43B9FFFF},
                     {"arch_color", CD_SETTING_COLOR, 0xA272FFFF},
                     {"outer_color", CD_SETTING_COLOR, 0x39E5C7FF},
                     {"group_colors", CD_SETTING_TOGGLE, 1},
                     {"camera_mode", CD_SETTING_CHOICE, 0, 0, "orbit", 0, 0, {"fixed", "orbit", "cinematic"}},
                     {"camera_speed", CD_SETTING_NUMBER, 0, 1, {}, .25, 2},
                     {"camera_motion", CD_SETTING_NUMBER, 0, 1, {}, 0, 1.5},
                     {"scene_drag", CD_SETTING_CHOICE, 0, 0, "shift", 0, 0, {"shift", "always"}}});
    configure(settings);
    subscribe();
}

Instance::~Instance() {
    releaseGesture();
}

CdResult Instance::configure(const cdsdk::Settings& values) {
    if (!impl_->scene.available() || !impl_->world.available() ||
        !(impl_->world.capabilities().flags & CD_SCENE3D_WORLD_FOUNTAIN)) {
        return CD_ERROR_UNSUPPORTED;
    }
    CdScene3DOptions options{};
    options.struct_size = sizeof(options);
    options.asset_path = "builtin:fountain";
    options.flags = CD_SCENE3D_ANIMATE;
    if (values.at("interactive").integer) {
        options.flags |= CD_SCENE3D_INTERACTIVE;
    }
    if (!values.at("playing").integer || impl_->paused) {
        options.flags |= CD_SCENE3D_PAUSED;
    }
    options.bounds = {6, 6, std::max(1., impl_->width - 12), std::max(1., impl_->height - 12)};
    options.fps = values.at("fps").text == "60" ? 60 : 30;
    options.animation_speed = values.at("speed").number;
    options.yaw = values.at("yaw").number;
    options.pitch = values.at("pitch").number;
    options.distance = values.at("distance").number;
    options.metallic = .8f;
    options.roughness = .22f;
    options.color = {57, 192, 255, 255};
    return impl_->scene.configure(&options);
}

void Instance::submit() {
    impl_->pending = true;
    if (impl_->paused || impl_->scene.snapshot().state != CD_SCENE3D_READY) {
        return;
    }
    nlohmann::json bands = nlohmann::json::array();
    for (float value : impl_->bands) {
        bands.push_back(std::round(value * 10000) / 10000);
    }
    const auto color = uint32_t(settings.at("color").integer);
    const auto document = nlohmann::json{
        {"type", "fountain"},
        {"bands", bands},
        {"gain", settings.at("gain").number},
        {"sample_rate", impl_->sampleRate},
        {"rhythm_strength", 1.2},
        {"density", settings.at("density").number},
        {"radius", settings.at("radius").number},
        {"light", settings.at("theme").text == "light"},
        {"colored", settings.at("colored_lights").integer != 0},
        {"color",
         {double((color >> 24) & 255) / 255, double((color >> 16) & 255) / 255, double((color >> 8) & 255) / 255}}};
    auto packet = document;
    for (const auto* key : {"pattern", "camera_mode"}) {
        packet[key] = settings.at(key).text;
    }
    for (const auto* key : {"choreography", "random_choreography", "beat_sync", "group_colors"}) {
        packet[key] = settings.at(key).integer != 0;
    }
    for (const auto* key : {"choreography_speed", "direction", "spread", "jet_height", "jet_size", "nozzle_size",
                            "camera_speed", "camera_motion"}) {
        packet[key] = settings.at(key).number;
    }
    for (const auto* key : {"center_color", "arch_color", "outer_color"}) {
        const auto packed = uint32_t(settings.at(key).integer);
        packet[key] = {double((packed >> 24) & 255) / 255, double((packed >> 16) & 255) / 255,
                       double((packed >> 8) & 255) / 255};
    }
    const auto bytes = packet.dump();
    impl_->pending = impl_->world.command(bytes) != CD_OK;
    trace();
}

void Instance::subscribe() {
    impl_->watch.reset();
    impl_->status.reset();
    impl_->bands.fill(0);
    if (impl_->paused || !settings.at("playing").integer || !settings.at("music_reactive").integer) {
        submit();
        return;
    }
    const cdsdk::Services services(impl_->create.host, impl_->create.host_context);
    const CdAudioOptions options{sizeof(CdAudioOptions), 63, 30, 0, nullptr};
    impl_->status = services.audioStatus(CD_SERVICE_FFT, options, [this](const CdAudioStatus& status) {
        impl_->audioStatus = status.status;
        if (status.status != CD_DATA_READY) {
            impl_->bands.fill(0);
            submit();
        }
    });
    impl_->watch = services.audio(CD_SERVICE_FFT, options, [this](const cdsdk::AudioSnapshot& audio) {
        ++impl_->audioPackets;
        impl_->audioStatus = CD_DATA_READY;
        impl_->sampleRate = audio.sampleRate >= 8000 && audio.sampleRate <= 384000 ? audio.sampleRate : 48000;
        impl_->bands.fill(0);
        for (size_t i = 0; i < std::min(audio.samples.size(), impl_->bands.size()); ++i) {
            impl_->bands[i] = std::isfinite(audio.samples[i]) ? std::clamp(audio.samples[i], 0.f, 1.f) : 0;
        }
        impl_->rawPeak = std::max(impl_->rawPeak, *std::max_element(impl_->bands.begin(), impl_->bands.end()));
        submit();
    });
}

void Instance::trace() {
    if (!impl_->traceRemaining || !impl_->create.host || !impl_->create.host->log) {
        return;
    }
    const auto now = impl_->environment.snapshot().monotonic_ms;
    if (now - impl_->traceAt < 1000) {
        return;
    }
    impl_->traceAt = now;
    --impl_->traceRemaining;
    std::array<char, 512> text{};
    const int count =
        std::snprintf(text.data(), text.size(),
                      "fountain3d-audio enabled=%lld sync=%lld choreography=%lld random=%lld status=%u packets=%llu "
                      "rawPeak=%.6f rate=%u gain=%.2f pending=%u",
                      static_cast<long long>(settings.at("music_reactive").integer),
                      static_cast<long long>(settings.at("beat_sync").integer),
                      static_cast<long long>(settings.at("choreography").integer),
                      static_cast<long long>(settings.at("random_choreography").integer), impl_->audioStatus,
                      static_cast<unsigned long long>(impl_->audioPackets), impl_->rawPeak, impl_->sampleRate,
                      settings.at("gain").number, impl_->pending ? 1u : 0u);
    if (count > 0) {
        impl_->create.host->log(impl_->create.host_context, 1, text.data(),
                                uint32_t(std::min(size_t(count), text.size() - 1)));
    }
    impl_->rawPeak = 0;
}

CdResult Instance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    if (const auto result = next.apply(values, count); result != CD_OK) {
        return result;
    }
    if (const auto result = configure(next); result != CD_OK) {
        return result;
    }
    if (!next.at("interactive").integer || next.at("scene_drag").text != settings.at("scene_drag").text) {
        releaseGesture();
    }
    settings = std::move(next);
    impl_->pending = true;
    subscribe();
    submit();
    return CD_OK;
}

void Instance::layoutChanged(const CdLayout& layout) {
    impl_->width = std::max(1., layout.logical_width);
    impl_->height = std::max(1., layout.logical_height);
    configure(settings);
    impl_->pending = true;
}

void Instance::setPaused(bool paused) {
    if (paused) {
        releaseGesture();
    }
    impl_->paused = paused;
    configure(settings);
    subscribe();
}

void Instance::input(const CdInput& input) {
    if (!settings.at("interactive").integer) {
        return;
    }
    if (input.kind == CD_INPUT_PRESS && (input.buttons & CD_BUTTON_LEFT)) {
        const bool rotate = settings.at("scene_drag").text == "always" || (input.modifiers & CD_MOD_SHIFT);
        if (!rotate || !impl_->interaction.capture) {
            return;
        }
        impl_->captured = impl_->interaction.capture(impl_->create.host_context, 1) == CD_OK;
        if (!impl_->captured) {
            return;
        }
    }
    if ((input.kind == CD_INPUT_MOVE || input.kind == CD_INPUT_RELEASE || input.kind == CD_INPUT_CANCEL ||
         input.kind == CD_INPUT_LEAVE) &&
        !impl_->captured) {
        return;
    }
    impl_->scene.input(input);
    if (input.kind == CD_INPUT_RELEASE || input.kind == CD_INPUT_CANCEL || input.kind == CD_INPUT_LEAVE) {
        if (impl_->captured && impl_->interaction.capture) {
            impl_->interaction.capture(impl_->create.host_context, 0);
        }
        impl_->captured = false;
    }
}

void Instance::releaseGesture() {
    if (impl_->captured) {
        const CdInput cancel{sizeof(CdInput), CD_INPUT_CANCEL};
        impl_->scene.input(cancel);
        if (impl_->interaction.capture) {
            impl_->interaction.capture(impl_->create.host_context, 0);
        }
        impl_->captured = false;
    }
}

CdResult Instance::render(const CdFrame& frame) {
    if (!impl_->canvas.valid(frame)) {
        return CD_ERROR_ARGUMENT;
    }
    const auto status = impl_->scene.snapshot();
    if (status.state == CD_SCENE3D_READY && (status.epoch != impl_->epoch || impl_->pending)) {
        impl_->epoch = status.epoch;
        submit();
    }
    const auto pass = impl_->scene.pass();
    impl_->canvas.render(
        frame, {0, 0, frame.width / frame.device_pixel_ratio, frame.height / frame.device_pixel_ratio},
        [&](auto& draw, auto area) {
            if (pass == CD_SCENE3D_BACKGROUND || status.state == CD_SCENE3D_READY) {
                return;
            }
            cybercanvas::TextStyle text;
            text.size = 13;
            text.align = cybercanvas::TextAlign::Center;
            text.wrap = true;
            const auto label = status.state == CD_SCENE3D_FAILED ? L"喷泉加载失败\n" + cdsdk::fontWide(status.message)
                                                                 : std::wstring(L"澜 · 正在准备三维水景…");
            draw.text(label, text, {12, area.height * .3, std::max(1., area.width - 24), area.height * .4}, 0xBECDDCFF);
        });
    return CD_OK;
}

void Instance::invalidate() {
    impl_->scene.invalidate(3);
}

std::vector<uint8_t> Instance::saveState() {
    nlohmann::json state{{"version", 1}};
    const auto camera = impl_->scene.snapshot();
    for (const auto* key : kKeys) {
        const auto& value = settings.at(key);
        state[key] = {{"type", value.type}, {"integer", value.integer}, {"number", value.number}, {"text", value.text}};
    }
    if (camera.state == CD_SCENE3D_READY) {
        state["yaw"]["number"] = camera.yaw;
        state["pitch"]["number"] = std::clamp(double(camera.pitch), .15, 1.1);
        state["distance"]["number"] = std::clamp(double(camera.distance), 3.7, 8.);
    }
    const auto bytes = state.dump();
    return {bytes.begin(), bytes.end()};
}

CdResult Instance::restoreState(std::span<const uint8_t> bytes) {
    if (bytes.empty()) {
        return CD_OK;
    }
    if (bytes.size() > 65536) {
        return CD_ERROR_ARGUMENT;
    }
    const auto state = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (!state.is_object() || state.value("version", 0) != 1) {
        return CD_ERROR_ARGUMENT;
    }
    std::vector<std::string> texts;
    std::vector<CdSettingValue> values;
    texts.reserve(kKeys.size());
    values.reserve(kKeys.size());
    for (const auto* key : kKeys) {
        if (!state.contains(key)) {
            continue;
        }
        const auto& item = state.at(key);
        texts.push_back(item.value("text", std::string{}));
        values.push_back({sizeof(CdSettingValue), item.at("type").get<uint32_t>(), key,
                          item.value("integer", int64_t{}), item.value("number", 0.), texts.back().c_str()});
    }
    return applySettings(values.data(), uint32_t(values.size()));
}
}  // namespace cd::fountain3d
