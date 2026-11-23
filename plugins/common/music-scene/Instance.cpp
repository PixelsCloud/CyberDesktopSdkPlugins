#include "plugins/common/music-scene/Instance.h"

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
#include <string_view>
#include <utility>

namespace cd::musicscene {
namespace {
constexpr auto kKeys = std::to_array<const char*>({"playing",
                                                   "music_reactive",
                                                   "gain",
                                                   "density",
                                                   "point_size",
                                                   "glow",
                                                   "amplitude",
                                                   "propagation",
                                                   "speed",
                                                   "fps",
                                                   "theme",
                                                   "color",
                                                   "accent",
                                                   "flow_gradient",
                                                   "random_palette",
                                                   "gradient_color",
                                                   "interactive",
                                                   "yaw",
                                                   "pitch",
                                                   "distance",
                                                   "style",
                                                   "beat_sync",
                                                   "camera_motion",
                                                   "camera_speed",
                                                   "scene_drag",
                                                   "line_width",
                                                   "exposure",
                                                   "fill",
                                                   "camera_path",
                                                   "retention_seconds",
                                                   "camera_flythrough"});
}

struct Instance::Impl {
    CdCreateContext create;
    cdsdk::Scene3D scene;
    cdsdk::Scene3DWorld world;
    cdsdk::Canvas canvas;
    cdsdk::Environment environment;
    const bool creature;
    unsigned sampleRate = 48000, traceRemaining = 0;
    uint64_t audioPackets = 0, traceAt = 0;
    uint32_t audioStatus = CD_DATA_LOADING;
    float rawPeak = 0;
    CdInteractionApi interaction{};
    std::array<float, 63> bands{};
    double width = 320, height = 200, pixelRatio = 1;
    unsigned footprintCells = 8;
    uint64_t epoch = 0;
    bool paused = false, pending = true, captured = false, sentSilent = false;
    cdsdk::AudioWatch watch;
    cdsdk::AudioStatusWatch status;

    explicit Impl(const CdCreateContext& context)
        : create(context),
          scene(context),
          world(context),
          creature(context.plugin_id &&
                   std::string_view(context.plugin_id) == "com.cyberdesktop.music.space-creature") {
        canvas.bindGpu(context);
        environment.bind(context);
        std::array<char, 4> flag{};
        size_t size = 0;
        if (getenv_s(&size, flag.data(), flag.size(), "CD_AUDIO_WAVES_TRACE") == 0 && size == 2 && flag[0] == '1') {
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
               {"gain", CD_SETTING_NUMBER, 0, 1.8, {}, .25, 5},
               {"density", CD_SETTING_NUMBER, 0, 1, {}, .5, 1.5},
               {"point_size", CD_SETTING_NUMBER, 0, 1, {}, .5, 2.5},
               {"line_width", CD_SETTING_NUMBER, 0, .8, {}, .3, 2},
               {"exposure", CD_SETTING_NUMBER, 0, 1.2, {}, .5, 3},
               {"fill", CD_SETTING_NUMBER, 0, 96, {}, 65, 100},
               {"camera_path", CD_SETTING_CHOICE, 0, 0, "side", 0, 0, {"side", "orbit"}},
               {"glow", CD_SETTING_NUMBER, 0, 1, {}, 0, 2},
               {"amplitude", CD_SETTING_NUMBER, 0, 1, {}, .25, 2},
               {"propagation", CD_SETTING_NUMBER, 0, 1, {}, .5, 2},
               {"retention_seconds", CD_SETTING_NUMBER, 0, 5, {}, 2, 12},
               {"speed", CD_SETTING_NUMBER, 0, 1, {}, .25, 1.5},
               {"fps", CD_SETTING_CHOICE, 0, 0, "30", 0, 0, {"30", "60"}},
               {"theme", CD_SETTING_CHOICE, 0, 0, "color", 0, 0, {"color", "light", "dark"}},
               {"color", CD_SETTING_COLOR, 0x9BB9FFFF},
               {"accent", CD_SETTING_COLOR, 0x7872E8FF},
               {"flow_gradient", CD_SETTING_TOGGLE, 1},
               {"random_palette", CD_SETTING_TOGGLE, 1},
               {"gradient_color", CD_SETTING_COLOR, 0xFF74B6FF},
               {"interactive", CD_SETTING_TOGGLE, 1},
               {"yaw", CD_SETTING_NUMBER, 0, .65, {}, -1000, 1000},
               {"pitch", CD_SETTING_NUMBER, 0, .18, {}, -1, 1},
               {"distance", CD_SETTING_NUMBER, 0, 3.7, {}, 3.7, 8},
               {"beat_sync", CD_SETTING_TOGGLE, 1},
               {"camera_motion", CD_SETTING_TOGGLE, 1},
               {"camera_flythrough", CD_SETTING_TOGGLE, 1},
               {"camera_speed", CD_SETTING_NUMBER, 0, 1, {}, .25, 2},
               {"scene_drag", CD_SETTING_CHOICE, 0, 0, "shift", 0, 0, {"shift", "always"}}},
      impl_(std::make_unique<Impl>(context)) {
    if (!impl_->creature) {
        settings.define({{"style", CD_SETTING_CHOICE, 0, 0, "tunnel", 0, 0, {"tunnel", "halo", "vortex"}}});
    }
    configure(settings);
    subscribe();
}

Instance::~Instance() {
    releaseGesture();
}

CdResult Instance::configure(const cdsdk::Settings& values) {
    if (!impl_->scene.available() || !impl_->world.available() ||
        !(impl_->world.capabilities().flags &
          (impl_->creature ? CD_SCENE3D_WORLD_SPACE_CREATURE : CD_SCENE3D_WORLD_AUDIO_WAVES))) {
        return CD_ERROR_UNSUPPORTED;
    }
    CdScene3DOptions options{};
    options.struct_size = sizeof(options);
    options.asset_path = impl_->creature ? "builtin:space-creature" : "builtin:audio-waves";
    options.flags = CD_SCENE3D_ANIMATE;
    if (values.at("interactive").integer) {
        options.flags |= CD_SCENE3D_INTERACTIVE;
    }
    if (!values.at("playing").integer || impl_->paused) {
        options.flags |= CD_SCENE3D_PAUSED;
    }
    options.bounds = {0, 0, impl_->width, impl_->height};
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
    if (impl_->paused || impl_->scene.snapshot().state != CD_SCENE3D_READY) {
        impl_->pending = true;
        return;
    }
    const bool silent = std::all_of(impl_->bands.begin(), impl_->bands.end(), [](float value) {
        return value < .00005f;
    });
    if (silent && impl_->sentSilent && !impl_->pending) {
        trace();
        return;
    }
    nlohmann::json bands = nlohmann::json::array();
    for (float value : impl_->bands) {
        bands.push_back(std::round(value * 10000) / 10000);
    }
    nlohmann::json packet{{"type", impl_->creature ? "space-creature" : "audio-waves"},
                          {"bands", bands},
                          {"sample_rate", impl_->sampleRate},
                          {"pixel_scale", impl_->pixelRatio},
                          {"footprint_cells", impl_->footprintCells},
                          {"camera_path", settings.at("camera_path").text},
                          {"light", settings.at("theme").text == "light"}};
    for (const auto* key : {"gain", "density", "point_size", "glow", "amplitude", "propagation", "camera_speed",
                            "line_width", "exposure", "retention_seconds"}) {
        packet[key] = settings.at(key).number;
    }
    if (!impl_->creature) {
        packet["style"] = settings.at("style").text;
    }
    packet["fill"] = settings.at("fill").number / 100;
    for (const auto* key : {"beat_sync", "camera_motion", "camera_flythrough", "flow_gradient", "random_palette"}) {
        packet[key] = settings.at(key).integer != 0;
    }
    for (const auto* key : {"color", "accent", "gradient_color"}) {
        const auto value = uint32_t(settings.at(key).integer);
        packet[key] = {double((value >> 24) & 255) / 255, double((value >> 16) & 255) / 255,
                       double((value >> 8) & 255) / 255};
    }
    const auto bytes = packet.dump();
    impl_->pending = impl_->world.command(bytes) != CD_OK;
    impl_->sentSilent = silent && !impl_->pending;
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
    const int count = std::snprintf(
        text.data(), text.size(),
        "audio-waves-input enabled=%lld sync=%lld status=%u packets=%llu rawPeak=%.6f rate=%u gain=%.2f pending=%u",
        static_cast<long long>(settings.at("music_reactive").integer),
        static_cast<long long>(settings.at("beat_sync").integer), impl_->audioStatus,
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
    impl_->footprintCells = std::clamp<unsigned>(layout.cell_count, 8, 48);
    impl_->pixelRatio = std::clamp(layout.device_pixel_ratio, .5, 4.);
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
            const std::wstring name = impl_->creature ? L"太空生物" : L"三维音浪";
            const auto label = status.state == CD_SCENE3D_FAILED
                                   ? name + L"加载失败\n" + cdsdk::fontWide(status.message)
                                   : L"正在准备" + name + L"…";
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
        if (impl_->creature && std::string_view(key) == "style") {
            continue;
        }
        const auto& value = settings.at(key);
        state[key] = {{"type", value.type}, {"integer", value.integer}, {"number", value.number}, {"text", value.text}};
    }
    if (camera.state == CD_SCENE3D_READY) {
        state["yaw"]["number"] = camera.yaw;
        state["pitch"]["number"] = std::clamp(double(camera.pitch), -1., 1.);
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
        if (impl_->creature && std::string_view(key) == "style") {
            continue;
        }
        if (!state.contains(key)) {
            continue;
        }
        const auto& item = state.at(key);
        texts.push_back(item.value("text", std::string{}));
        if (std::string_view(key) == "style" && texts.back() == "space-creature") {
            texts.back() = "tunnel";
        }
        values.push_back({sizeof(CdSettingValue), item.at("type").get<uint32_t>(), key,
                          item.value("integer", int64_t{}), item.value("number", 0.), texts.back().c_str()});
    }
    return applySettings(values.data(), uint32_t(values.size()));
}
}  // namespace cd::musicscene
