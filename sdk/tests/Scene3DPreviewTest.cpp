#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

#include "sdk/cpp/Scene3DWorld.h"
#include "sdk/cpp/Services.h"
#include "sdk/services/Live2D.h"
#include "sdk/services/Scene3D.h"
#include "tools/Runtime.h"

namespace {
void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
}  // namespace

int main(int argc, char** argv) try {
    require(argc == 3, "Plugin directory and fixed output directory required");
    const auto root = std::filesystem::absolute(cdsdk::utf8Path(argv[1]));
    const QDir output(QString::fromUtf8(argv[2]));
    QDir().mkpath(output.absolutePath());
    cdsdk::pb::PluginDescriptor descriptor;
    cdsdk::Error error;
    require(cdsdk::loadDirectoryDescriptor(root, &descriptor, &error), "3D descriptor unavailable");
    cdsdk::NativeModule module;
    require(module.open(root, descriptor, &error), "3D plugin DLL unavailable");
    cdsdk::NativeInstance instance;
    require(instance.create(module, root, "public-scene3d-preview", &error), "3D instance unavailable");
    cdsdk::Services services(&instance.host.api, &instance.host);
    CdScene3DApi api{};
    require(services.query(CD_SERVICE_SCENE3D, api) == CD_OK, "3D SDK preview service missing");
    std::array<unsigned char, CD_SCENE3D_BASE_SIZE + 8> shortTable;
    shortTable.fill(0xA5);
    require(instance.host.extended.query_service(&instance.host, CD_SERVICE_SCENE3D, 1, shortTable.data(),
                                                 CD_SCENE3D_BASE_SIZE) == CD_OK,
            "Short service table rejected");
    require(std::all_of(shortTable.end() - 8, shortTable.end(),
                        [](auto byte) {
                            return byte == 0xA5;
                        }),
            "Short service table overwrote caller memory");
    CdScene3DCapabilities caps{sizeof(caps)};
    require(api.capabilities(&instance.host, &caps) == CD_OK && caps.max_joints == 128 && caps.max_morph_targets == 8,
            "3D capabilities are incomplete");
    CdCell cells[]{{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    CdLayout layout{sizeof(layout),     0, 0, 4, cells, 384, 384, 1, {0, 0, 384, 384}, {20, 22, 25, 255},
                    {70, 140, 210, 255}};
    instance.api.layout_changed(instance.api.instance, &layout);
    CdSettingValue settings[]{{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_background", 0},
                              {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "playing", 0}};
    require(instance.api.apply_settings(instance.api.instance, settings, 2) == CD_OK, "Preview settings failed");
    std::vector<uint8_t> pixels;
    CdScene3DStatus state{sizeof(state)};
    const auto start = std::chrono::steady_clock::now();
    unsigned visible = 0;
    do {
        instance.host.tick(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        require(instance.render(384, 384, 1, &pixels, &error), "3D preview composition failed");
        require(api.snapshot(&instance.host, &state) == CD_OK, "3D snapshot failed");
        if (state.state == CD_SCENE3D_FAILED) {
            throw std::runtime_error(state.message);
        }
        visible = 0;
        for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
            visible += pixels[i + 2] > pixels[i] + 12 && pixels[i + 3] > 128;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    } while ((state.state != CD_SCENE3D_READY || visible < 200) &&
             std::chrono::steady_clock::now() - start < std::chrono::seconds(25));
    require(state.state == CD_SCENE3D_READY && visible >= 200, "SDK preview never captured real 3D geometry");
    QImage image(pixels.data(), 384, 384, 384 * 4, QImage::Format_RGBA8888_Premultiplied);
    require(image.save(output.filePath("sdk-preview.png")), "Could not save SDK output");
    CdScene3DWorldApi world{};
    require(services.query(CD_SERVICE_SCENE3D_WORLD, world) == CD_OK, "Shared-world preview service missing");

    struct BoundedCaps {
        CdScene3DWorldCapabilities value{8};
        unsigned char sentinel[16];
    } bounded;

    std::memset(bounded.sentinel, 0xA5, sizeof(bounded.sentinel));
    require(world.capabilities(&instance.host, &bounded.value) == CD_OK && bounded.value.struct_size == 8 &&
                std::all_of(std::begin(bounded.sentinel), std::end(bounded.sentinel),
                            [](auto v) {
                                return v == 0xA5;
                            }),
            "World capability prefix overwrote caller memory");
    CdScene3DWorldCapabilities worldCaps{sizeof(worldCaps)};
    require(world.capabilities(&instance.host, &worldCaps) == CD_OK && worldCaps.max_entities == 32 &&
                (worldCaps.flags & CD_SCENE3D_WORLD_DEPTH),
            "World/physics capability inventory missing");
    QJsonArray worlds;
    const bool physicsAvailable = (worldCaps.flags & CD_SCENE3D_WORLD_PHYSICS) != 0;
    for (const auto* mode : {"shared", "physics"}) {
        if (!physicsAvailable && std::strcmp(mode, "physics") == 0) {
            const CdSettingValue physical{sizeof(CdSettingValue), CD_SETTING_CHOICE, "scene_mode", 0, 0, "physics"};
            require(instance.api.apply_settings(instance.api.instance, &physical, 1) == CD_ERROR_UNSUPPORTED,
                    "Rendering-only host accepted Physics3D configuration");
            continue;
        }
        const CdSettingValue modeSettings[]{{sizeof(CdSettingValue), CD_SETTING_CHOICE, "scene_mode", 0, 0, mode},
                                            {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "playing", 1}};
        require(instance.api.apply_settings(instance.api.instance, modeSettings, 2) == CD_OK, "World settings failed");
        const auto loading = std::chrono::steady_clock::now();
        QJsonObject document;
        do {
            instance.host.tick(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
            require(instance.render(384, 384, 1, &pixels, &error), "World preview composition failed");
            require(api.snapshot(&instance.host, &state) == CD_OK && state.state != CD_SCENE3D_FAILED, state.message);
            uint32_t needed = 0;
            require(world.snapshot(&instance.host, nullptr, 0, &needed) == CD_OK && needed > 0 && needed < 65536,
                    "World snapshot size query failed");
            std::vector<char> json(needed);
            require(world.snapshot(&instance.host, json.data(), needed, &needed) == CD_OK && json.back() == 0,
                    "World snapshot copy failed");
            document = QJsonDocument::fromJson(json.data()).object();
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        } while ((state.state != CD_SCENE3D_READY || document.value("entities").toArray().isEmpty()) &&
                 std::chrono::steady_clock::now() - loading < std::chrono::seconds(25));
        require(state.state == CD_SCENE3D_READY && !document.value("entities").toArray().isEmpty(),
                "World preview never became ready");
        char sentinel = 'x';
        uint32_t needed = 0;
        require(world.snapshot(&instance.host, &sentinel, 0, &needed) == CD_ERROR_BUFFER && sentinel == 'x',
                "World snapshot short buffer changed memory");
        constexpr char invalid[] = R"({"type":"impulse","id":"missing","value":[0,1,0]})";
        require(world.command(&instance.host, invalid, sizeof(invalid) - 1) == CD_ERROR_ARGUMENT,
                "Unknown world entity accepted");
        constexpr char reset[] = R"({"type":"reset"})";
        require(world.command(&instance.host, reset, sizeof(reset) - 1) == CD_OK, "World reset command rejected");
        QImage worldImage(pixels.data(), 384, 384, 384 * 4, QImage::Format_RGBA8888_Premultiplied);
        require(worldImage.save(output.filePath(QString("sdk-%1.png").arg(mode))), "World preview artifact failed");
        worlds.append(document);
    }
    bool backendExclusive = false;
    CdLive2DApi live{};
    if (services.query(CD_SERVICE_LIVE2D, live) == CD_OK) {
        const auto path = (root / "licenses").generic_u8string();
        const std::string directory(path.begin(), path.end());
        CdLive2DOptions liveOptions{sizeof(liveOptions), 30, directory.c_str(), "", "", 1, 0, 0, 0, 1, 1, 0};
        require(live.configure(&instance.host, &liveOptions) == CD_ERROR_BUSY,
                "SDK admitted simultaneous Live2D and Scene3D");
        require(world.configure(&instance.host, nullptr, nullptr, 0) == CD_OK, "World unload rejected");
        require(live.configure(&instance.host, &liveOptions) == CD_OK,
                "Live2D backend did not become available after world unload");
        CdScene3DOptions sceneOptions{};
        sceneOptions.struct_size = sizeof(sceneOptions);
        sceneOptions.bounds = {6, 6, 372, 372};
        sceneOptions.fps = 30;
        sceneOptions.distance = 4;
        sceneOptions.roughness = .3f;
        const auto preset = cdsdk::scene3DWorldPreset("shared");
        require(world.configure(&instance.host, &sceneOptions, preset.data(), uint32_t(preset.size())) == CD_ERROR_BUSY,
                "SDK ignored the active Live2D backend");
        liveOptions.directory = "";
        require(live.configure(&instance.host, &liveOptions) == CD_OK, "Live2D unload rejected");
        require(world.configure(&instance.host, &sceneOptions, preset.data(), uint32_t(preset.size())) == CD_OK,
                "World backend stayed busy after Live2D unload");
        backendExclusive = true;
    }
    QFile report(output.filePath("sdk-preview.json"));
    require(report.open(QIODevice::WriteOnly | QIODevice::Truncate), "Could not save SDK report");
    report.write(QJsonDocument(QJsonObject{{"passed", true},
                                           {"visible_geometry_pixels", int(visible)},
                                           {"short_table_canary", true},
                                           {"worlds", worlds},
                                           {"backend_exclusivity", backendExclusive},
                                           {"physics_available", physicsAvailable},
                                           {"frames", double(state.frames)},
                                           {"readback", "Explicit standalone SDK preview/export only"}})
                     .toJson());
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
