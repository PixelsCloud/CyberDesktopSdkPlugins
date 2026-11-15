#include <sdk/Settings.h>
#include <sdk/cpp/Plugin.h>
#include <sdk/cpp/Scene3D.h>
#include <sdk/cpp/Scene3DWorld.h>
#include <sdk/services/Interaction.h>

#include <algorithm>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace {
class SharedWorld final {
public:
    explicit SharedWorld(const CdCreateContext& context);
    ~SharedWorld();
    CdResult render(const CdFrame& frame);
    void input(const CdInput& input);
    void layoutChanged(const CdLayout& layout);
    CdResult applySettings(const CdSettingValue* values, uint32_t count);
    std::vector<uint8_t> saveState();
    CdResult restoreState(std::span<const uint8_t> bytes);
    cdsdk::Settings settings;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    CdResult configure(const cdsdk::Settings& values);
};

struct SharedWorld::Impl {
    cdsdk::Scene3D scene;
    cdsdk::Scene3DWorld world;
    CdInteractionApi interaction{};
    void* hostContext = nullptr;
    bool captured = false;
    double width = 480, height = 480;
    explicit Impl(const CdCreateContext& context);
};

SharedWorld::Impl::Impl(const CdCreateContext& context)
    : scene(context), world(context), hostContext(context.host_context) {
    if (context.host && context.host->struct_size >= sizeof(CdServiceHostApi)) {
        const auto* host = reinterpret_cast<const CdServiceHostApi*>(context.host);
        if (host->query_service &&
            host->query_service(hostContext, CD_SERVICE_INTERACTION, 1, &interaction, sizeof(interaction)) == CD_OK &&
            interaction.enable) {
            interaction.enable(hostContext, 1);
        }
    }
}

SharedWorld::SharedWorld(const CdCreateContext& context)
    : settings{{"scene", CD_SETTING_CHOICE, 0, 0, "shared", 0, 0, {"shared", "physics"}},
               {"playing", CD_SETTING_TOGGLE, 1}},
      impl_(std::make_unique<Impl>(context)) {}

SharedWorld::~SharedWorld() = default;

CdResult SharedWorld::configure(const cdsdk::Settings& values) {
    if (!impl_->world.available()) {
        return CD_ERROR_UNSUPPORTED;
    }
    if (values.at("scene").text == "physics" && !(impl_->world.capabilities().flags & CD_SCENE3D_WORLD_PHYSICS)) {
        return CD_ERROR_UNSUPPORTED;
    }
    CdScene3DOptions options{};
    options.struct_size = sizeof(options);
    options.flags = CD_SCENE3D_INTERACTIVE | CD_SCENE3D_IBL | CD_SCENE3D_SHADOWS;
    if (!values.at("playing").integer) {
        options.flags |= CD_SCENE3D_PAUSED;
    }
    options.bounds = {6, 6, std::max(1., impl_->width - 12), std::max(1., impl_->height - 12)};
    options.fps = 30;
    options.yaw = .45;
    options.pitch = .25;
    options.distance = 4;
    options.animation_speed = 1;
    options.roughness = .3f;
    return impl_->world.configure(&options, cdsdk::scene3DWorldPreset(values.at("scene").text));
}

CdResult SharedWorld::render(const CdFrame&) {
    return CD_OK;
}

void SharedWorld::input(const CdInput& input) {
    if (input.kind == CD_INPUT_PRESS && (input.buttons & CD_BUTTON_LEFT) && impl_->interaction.capture) {
        impl_->captured = impl_->interaction.capture(impl_->hostContext, 1) == CD_OK;
    }
    impl_->scene.input(input);
    if (impl_->captured &&
        (input.kind == CD_INPUT_RELEASE || input.kind == CD_INPUT_CANCEL || input.kind == CD_INPUT_LEAVE)) {
        impl_->interaction.capture(impl_->hostContext, 0);
        impl_->captured = false;
    }
}

void SharedWorld::layoutChanged(const CdLayout& layout) {
    impl_->width = layout.logical_width;
    impl_->height = layout.logical_height;
    configure(settings);
}

CdResult SharedWorld::applySettings(const CdSettingValue* values, uint32_t count) {
    auto next = settings;
    auto result = next.apply(values, count);
    if (result == CD_OK) {
        result = configure(next);
    }
    if (result == CD_OK) {
        settings = std::move(next);
    }
    return result;
}

std::vector<uint8_t> SharedWorld::saveState() {
    return {};
}

CdResult SharedWorld::restoreState(std::span<const uint8_t> bytes) {
    return bytes.empty() ? CD_OK : CD_ERROR_UNSUPPORTED;
}
}  // namespace

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<SharedWorld>::query(abi, output, size, "org.cyberdesktop.sdk.shared-world", "1.0.0");
}
