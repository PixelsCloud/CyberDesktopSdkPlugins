#include <QDir>
#include <QFile>
#include <QImage>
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

#include "sdk/cpp/Services.h"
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
    QFile report(output.filePath("sdk-preview.json"));
    require(report.open(QIODevice::WriteOnly | QIODevice::Truncate), "Could not save SDK report");
    report.write(QJsonDocument(QJsonObject{{"passed", true},
                                           {"visible_geometry_pixels", int(visible)},
                                           {"short_table_canary", true},
                                           {"frames", double(state.frames)},
                                           {"readback", "Explicit standalone SDK preview/export only"}})
                     .toJson());
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
