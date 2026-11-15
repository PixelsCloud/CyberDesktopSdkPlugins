#include "plugins/scene3d-suite/Instance.h"

#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/WindowsFonts.h>
#include <sdk/cpp/Scene3D.h>
#include <sdk/cpp/Scene3DWorld.h>
#include <sdk/services/Interaction.h>
#include <sdk/services/SettingsChoices.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

namespace cd::orbit {
namespace {
constexpr std::array<const char*, 20> kStateKeys{
    "scene_mode", "floor_color", "glass_color",     "asset",
    "animation",  "playing",     "interactive",     "shadows",
    "ibl",        "fps",         "speed",           "yaw",
    "pitch",      "distance",    "metallic",        "roughness",
    "color",      "theme",       "show_background", "background_corner_radius"};
}  // namespace

struct Instance::Impl {
    cdsdk::Scene3D scene;
    cdsdk::Scene3DWorld world;
    nlohmann::json restored;
    std::string manifest;
    cdsdk::Canvas canvas;
    CdInteractionApi interaction{};
    CdSettingsChoicesApi choices{};
    std::string inventory;
    void* context;
    double width = 1, height = 1;
    bool pressed = false;

    explicit Impl(const CdCreateContext& create) : scene(create), world(create), context(create.host_context) {
        canvas.bindGpu(create);
        if (create.host && create.host->struct_size >= sizeof(CdServiceHostApi)) {
            const auto* host = reinterpret_cast<const CdServiceHostApi*>(create.host);
            if (host->query_service) {
                host->query_service(context, CD_SERVICE_SETTINGS_CHOICES, 1, &choices, sizeof(choices));
            }
            if (host->query_service &&
                host->query_service(context, CD_SERVICE_INTERACTION, 1, &interaction, sizeof(interaction)) == CD_OK &&
                interaction.enable) {
                interaction.enable(context, 1);
            }
        }
    }
};

Instance::Instance(const CdCreateContext& context)
    : settings{{"scene_mode", CD_SETTING_CHOICE, 0, 0, "model", 0, 0, {"model", "shared", "physics"}},
               {"floor_color", CD_SETTING_COLOR, 0x273346FF},
               {"glass_color", CD_SETTING_COLOR, 0x72E5C484},
               {"asset", CD_SETTING_TEXT, 0, 0, "builtin:orbit", 0, 4096},
               {"animation", CD_SETTING_CHOICE, 0, 0, "auto", 0, 0, {"auto"}},
               {"playing", CD_SETTING_TOGGLE, 1},
               {"interactive", CD_SETTING_TOGGLE, 1},
               {"shadows", CD_SETTING_TOGGLE, 1},
               {"ibl", CD_SETTING_TOGGLE, 1},
               {"fps", CD_SETTING_CHOICE, 0, 0, "30", 0, 0, {"30", "60"}},
               {"speed", CD_SETTING_NUMBER, 0, .3, {}, 0, 4},
               {"yaw", CD_SETTING_NUMBER, 0, .45, {}, -1000, 1000},
               {"pitch", CD_SETTING_NUMBER, 0, .25, {}, -1.45, 1.45},
               {"distance", CD_SETTING_NUMBER, 0, 4, {}, 1.3, 20},
               {"metallic", CD_SETTING_NUMBER, 0, .85, {}, 0, 1},
               {"roughness", CD_SETTING_NUMBER, 0, .24, {}, .04, 1},
               {"color", CD_SETTING_COLOR, 0x408ED9FF},
               {"theme", CD_SETTING_CHOICE, 0, 0, "color", 0, 0, {"color", "light", "dark"}}},
      impl_(std::make_unique<Impl>(context)) {
    cdsdk::modernDefaults(settings, cdsdk::WidgetColorway::Sky);
    std::vector<std::string> clips{"auto"};
    for (unsigned index = 0; index < 64; ++index) {
        clips.push_back("clip:" + std::to_string(index));
    }
    settings.setChoices("animation", std::move(clips), "auto");
}

Instance::~Instance() = default;

CdResult Instance::configure(const cdsdk::Settings& values) {
    CdScene3DOptions options{};
    options.struct_size = sizeof(options);
    for (const auto& flag : {std::pair{"playing", CD_SCENE3D_ANIMATE},
                             {"interactive", CD_SCENE3D_INTERACTIVE},
                             {"shadows", CD_SCENE3D_SHADOWS},
                             {"ibl", CD_SCENE3D_IBL}}) {
        if (values.at(flag.first).integer) {
            options.flags |= flag.second;
        }
    }
    options.asset_path = values.at("asset").text.c_str();
    options.animation = values.at("animation").text == "auto" ? "" : values.at("animation").text.c_str();
    options.bounds = {6, 6, std::max(1., impl_->width - 12), std::max(1., impl_->height - 12)};
    options.fps = values.at("fps").text == "60" ? 60 : 30;
    options.animation_speed = values.at("speed").number;
    options.yaw = values.at("yaw").number;
    options.pitch = values.at("pitch").number;
    options.distance = values.at("distance").number;
    options.metallic = float(values.at("metallic").number);
    options.roughness = float(values.at("roughness").number);
    const auto color = uint32_t(values.at("color").integer);
    options.color = {uint8_t(color >> 24), uint8_t(color >> 16), uint8_t(color >> 8), uint8_t(color)};
    if (!values.at("playing").integer) {
        options.flags |= CD_SCENE3D_PAUSED;
    }
    auto suffix =
        values.at("asset").text.substr(values.at("asset").text.size() > 8 ? values.at("asset").text.size() - 8 : 0);
    std::transform(suffix.begin(), suffix.end(), suffix.begin(), [](unsigned char value) {
        return char(std::tolower(value));
    });
    const bool referenced = values.at("scene_mode").text == "model" && suffix == ".cdscene";
    if (values.at("scene_mode").text == "model" && !referenced) {
        impl_->manifest.clear();
        return impl_->scene.available() ? impl_->scene.configure(&options) : CD_OK;
    }
    if (!impl_->world.available()) {
        return CD_ERROR_UNSUPPORTED;
    }
    if (values.at("scene_mode").text == "physics" && !(impl_->world.capabilities().flags & CD_SCENE3D_WORLD_PHYSICS)) {
        return CD_ERROR_UNSUPPORTED;
    }
    auto document = referenced ? nlohmann::json{{"version", 1}, {"source", values.at("asset").text}}
                               : nlohmann::json::parse(cdsdk::scene3DWorldPreset(values.at("scene_mode").text));
    const auto factor = [&](const char* key) {
        const auto packed = uint32_t(values.at(key).integer);
        nlohmann::json color = nlohmann::json::array();
        for (int shift : {24, 16, 8}) {
            const double component = double((packed >> shift) & 255) / 255;
            color.push_back(component <= .04045 ? component / 12.92 : std::pow((component + .055) / 1.055, 2.4));
        }
        color.push_back(double(packed & 255) / 255);
        return color;
    };
    if (!referenced) {
        for (auto& entity : document["entities"]) {
            if (entity.value("visible", true)) {
                const auto id = entity.value("id", std::string{});
                entity["material"]["color"] = factor(id == "floor"   ? "floor_color"
                                                     : id == "glass" ? "glass_color"
                                                                     : "color");
            }
        }
    }
    const auto manifest = document.dump();
    if (!impl_->restored.is_null()) {
        document["state"] = impl_->restored;
    } else if (values.at("scene_mode").text == settings.at("scene_mode").text &&
               values.at("asset").text == settings.at("asset").text && !impl_->manifest.empty() &&
               impl_->manifest != manifest) {
        std::string snapshot;
        if (impl_->world.snapshot(snapshot) == CD_OK) {
            auto checkpoint = nlohmann::json::parse(snapshot, nullptr, false);
            if (checkpoint.is_object() && checkpoint.contains("entities")) {
                document["state"] = {{"entities", checkpoint["entities"]}};
            }
        }
    }
    const auto result = impl_->world.configure(&options, document.dump());
    if (result == CD_OK) {
        impl_->manifest = manifest;
        impl_->restored = nullptr;
    }
    return result;
}

CdResult Instance::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    const auto result = next.apply(values, count);
    if (result != CD_OK || next.at("asset").text.empty()) {
        return result != CD_OK ? result : CD_ERROR_ARGUMENT;
    }
    if (next.at("asset").text != settings.at("asset").text ||
        next.at("scene_mode").text != settings.at("scene_mode").text) {
        const CdSettingValue automatic{sizeof(CdSettingValue), CD_SETTING_CHOICE, "animation", 0, 0, "auto"};
        if (next.apply(&automatic, 1) != CD_OK) {
            return CD_ERROR_INTERNAL;
        }
    }
    if (const auto configured = configure(next); configured != CD_OK) {
        return configured;
    }
    settings = std::move(next);
    return CD_OK;
}

void Instance::layoutChanged(const CdLayout& layout) {
    impl_->width = std::max(1., layout.logical_width);
    impl_->height = std::max(1., layout.logical_height);
    configure(settings);
}

void Instance::input(const CdInput& event) {
    if (!settings.at("interactive").integer) {
        return;
    }
    if (event.kind == CD_INPUT_PRESS && (event.buttons & CD_BUTTON_LEFT)) {
        impl_->pressed = impl_->interaction.capture && impl_->interaction.capture(impl_->context, 1) == CD_OK;
    }
    impl_->scene.input(event);
    if (event.kind == CD_INPUT_RELEASE || event.kind == CD_INPUT_CANCEL || event.kind == CD_INPUT_LEAVE) {
        if (impl_->pressed && impl_->interaction.capture) {
            impl_->interaction.capture(impl_->context, 0);
        }
        impl_->pressed = false;
    }
}

CdResult Instance::render(const CdFrame& frame) {
    if (!impl_->canvas.valid(frame)) {
        return CD_ERROR_ARGUMENT;
    }
    const auto state = impl_->scene.snapshot();
    const std::string inventory = settings.at("scene_mode").text +
                                  std::to_string(std::hash<std::string>{}(settings.at("asset").text)) +
                                  state.animations;
    if (state.state == CD_SCENE3D_READY && inventory != impl_->inventory) {
        auto names = nlohmann::json::parse(state.animations, nullptr, false);
        if (names.is_array()) {
            std::vector<std::string> ids{"auto"};
            nlohmann::json choices = nlohmann::json::array({{{"value", "auto"}, {"label", "自动 · 第一个动画"}}});
            for (unsigned index = 0; index < std::min(64u, state.animation_count); ++index) {
                const auto id = "clip:" + std::to_string(index);
                ids.push_back(id);
                choices.push_back({{"value", id},
                                   {"label", index < names.size() ? names[index].get<std::string>()
                                                                  : "Animation " + std::to_string(index + 1)}});
            }
            settings.setChoices("animation", std::move(ids), "auto");
            if (impl_->choices.publish) {
                const auto bytes =
                    nlohmann::json{
                        {"fields", {{"animation", {{"context", std::to_string(state.epoch)}, {"choices", choices}}}}}}
                        .dump();
                impl_->choices.publish(impl_->context, bytes.data(), uint32_t(bytes.size()));
            }
            impl_->inventory = inventory;
        }
    }
    const auto pass = impl_->scene.pass();
    auto appearance = cdsdk::widgetAppearance(settings);
    if (settings.at("theme").text != "color") {
        const auto palette = cdsdk::widgetThemePalette(settings.at("theme").text == "dark");
        appearance.surface = palette.surface;
        appearance.foreground = palette.foreground;
        appearance.secondary = palette.secondary;
    }
    impl_->canvas.render(
        frame, {0, 0, frame.width / frame.device_pixel_ratio, frame.height / frame.device_pixel_ratio},
        [&](auto& draw, auto area) {
            if (pass != CD_SCENE3D_FOREGROUND) {
                cdsdk::widgetBackground(draw, appearance,
                                        {6, 6, std::max(1., area.width - 12), std::max(1., area.height - 12)});
            }
            if (pass == CD_SCENE3D_BACKGROUND || (state.state == CD_SCENE3D_READY && pass != CD_SCENE3D_ALL)) {
                return;
            }
            cybercanvas::TextStyle font;
            font.size = 13;
            font.align = cybercanvas::TextAlign::Center;
            font.wrap = true;
            std::wstring text = state.state == CD_SCENE3D_FAILED ? L"3D 场景加载失败\n检查模型路径后重新应用设置"
                                : !impl_->scene.available() ? L"此版本尚未提供 3D 场景服务"
                                : pass == CD_SCENE3D_ALL && state.state == CD_SCENE3D_READY ? L"ORBIT · 3D"
                                                                                            : L"正在准备 3D 场景…";
            if (state.state == CD_SCENE3D_FAILED && state.message[0]) {
                text += L"\n" + cdsdk::fontWide(state.message);
            }
            draw.text(text, font, {12, area.height * .2, std::max(1., area.width - 24), area.height * .65},
                      appearance.foreground);
        });
    return CD_OK;
}

void Instance::invalidate() {
    impl_->scene.invalidate(3);
}

std::vector<uint8_t> Instance::saveState() {
    const auto camera = impl_->scene.snapshot();
    nlohmann::json data{{"version", 1}};
    {
        std::string snapshot;
        if (impl_->world.snapshot(snapshot) == CD_OK) {
            auto document = nlohmann::json::parse(snapshot, nullptr, false);
            if (document.is_object() && document.contains("entities")) {
                data["world_state"] = {{"entities", document["entities"]}};
            }
        }
    }
    for (const auto* key : kStateKeys) {
        const auto& value = settings.at(key);
        data[key] = {{"type", value.type}, {"integer", value.integer}, {"number", value.number}, {"text", value.text}};
    }
    if (camera.state == CD_SCENE3D_READY) {
        data["yaw"]["number"] = camera.yaw;
        data["pitch"]["number"] = camera.pitch;
        data["distance"]["number"] = camera.distance;
    }
    const auto bytes = data.dump();
    return {bytes.begin(), bytes.end()};
}

CdResult Instance::restoreState(std::span<const uint8_t> input) {
    const auto* bytes = input.data();
    const auto size = input.size();
    if (!size) {
        return CD_OK;
    }
    if (!bytes || size > 65536) {
        return CD_ERROR_ARGUMENT;
    }
    const auto data = nlohmann::json::parse(bytes, bytes + size, nullptr, false);
    if (data.is_discarded() || !data.is_object() || data.value("version", 0) != 1) {
        return CD_ERROR_ARGUMENT;
    }
    std::vector<std::string> texts;
    std::vector<CdSettingValue> values;
    texts.reserve(kStateKeys.size());
    values.reserve(kStateKeys.size());
    for (const auto* key : kStateKeys) {
        if (!data.contains(key)) {
            continue;
        }
        const auto& item = data.at(key);
        texts.push_back(item.value("text", std::string{}));
        values.push_back({sizeof(CdSettingValue), item.at("type").get<uint32_t>(), key,
                          item.value("integer", int64_t{}), item.value("number", 0.), texts.back().c_str()});
    }
    impl_->restored = data.value("world_state", nlohmann::json{});
    const auto result = applySettings(values.data(), uint32_t(values.size()));
    impl_->restored = nullptr;
    return result;
}
}  // namespace cd::orbit
