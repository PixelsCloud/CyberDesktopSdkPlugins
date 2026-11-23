#include <d3d11.h>
#include <dxgi1_2.h>
#include <psapi.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSize>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#include "runtime/scene3d/AssetTests.h"
#include "runtime/scene3d/Endurance.h"
#include "runtime/scene3d/Engine.h"
#include "runtime/scene3d/RecoveryTests.h"
#include "runtime/scene3d/Session.h"
#include "runtime/scene3d/WorldAssets.h"
#include "runtime/scene3d/WorldProtocol.h"
#include "sdk/services/Scene3D.h"

namespace {
using cd::scene3d::Engine;
using Microsoft::WRL::ComPtr;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

QImage capture(Engine& engine) {
    D3D11_TEXTURE2D_DESC description{};
    engine.output()->GetDesc(&description);
    description.BindFlags = description.MiscFlags = 0;
    description.Usage = D3D11_USAGE_STAGING;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    require(SUCCEEDED(engine.device()->CreateTexture2D(&description, nullptr, &staging)), "Capture allocation failed");
    engine.context()->CopyResource(staging.Get(), engine.output());
    engine.context()->Flush();
    QElapsedTimer deadline;
    deadline.start();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    for (;;) {
        const auto result =
            engine.context()->Map(staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (result == S_OK) {
            break;
        }
        require(result == DXGI_ERROR_WAS_STILL_DRAWING && deadline.elapsed() < 5000, "Capture exceeded deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    struct Unmap {
        ID3D11DeviceContext& context;
        ID3D11Texture2D& texture;

        ~Unmap() {
            context.Unmap(&texture, 0);
        }
    } cleanup{*engine.context(), *staging.Get()};

    QImage image(description.Width, description.Height, QImage::Format_ARGB32_Premultiplied);
    require(!image.isNull(), "Capture image allocation failed");
    for (unsigned row = 0; row < description.Height; ++row) {
        std::memcpy(image.scanLine(row), static_cast<const unsigned char*>(mapped.pData) + row * mapped.RowPitch,
                    description.Width * 4);
    }
    return image;
}

unsigned different(const QImage& first, const QImage& second) {
    require(first.size() == second.size(), "Different image dimensions");
    unsigned pixels = 0;
    for (int row = 0; row < first.height(); ++row) {
        const auto* a = reinterpret_cast<const QRgb*>(first.constScanLine(row));
        const auto* b = reinterpret_cast<const QRgb*>(second.constScanLine(row));
        for (int column = 0; column < first.width(); ++column) {
            pixels += a[column] != b[column];
        }
    }
    return pixels;
}

QJsonObject alpha(const QImage& image) {
    unsigned opaque = 0, transparent = 0, edge = 0, invalid = 0;
    for (int row = 0; row < image.height(); ++row) {
        const auto* pixels = reinterpret_cast<const QRgb*>(image.constScanLine(row));
        for (int column = 0; column < image.width(); ++column) {
            const auto color = pixels[column];
            const auto a = qAlpha(color);
            opaque += a == 255;
            transparent += a == 0;
            edge += a > 0 && a < 255;
            invalid += qRed(color) > a || qGreen(color) > a || qBlue(color) > a;
        }
    }
    require(opaque > 1000 && transparent > unsigned(image.width() * image.height() / 2) && edge > 0 && invalid == 0,
            "Scene geometry, transparent background, coverage or premultiplication is invalid");
    for (int column = 0; column < image.width(); ++column) {
        require(image.pixel(column, 0) == 0 && image.pixel(column, image.height() - 1) == 0,
                "The sample is clipped vertically");
    }
    for (int row = 0; row < image.height(); ++row) {
        require(image.pixel(0, row) == 0 && image.pixel(image.width() - 1, row) == 0,
                "The sample is clipped horizontally");
    }
    return {
        {"opaque", int(opaque)}, {"transparent", int(transparent)}, {"coverage", int(edge)}, {"invalid", int(invalid)}};
}

DXGI_ADAPTER_DESC1 adapter() {
    ComPtr<IDXGIFactory1> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))), "DXGI factory unavailable");
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> current;
        require(factory->EnumAdapters1(index, &current) == S_OK, "No hardware adapter");
        DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(current->GetDesc1(&description)), "Cannot identify adapter");
        if (!(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            return description;
        }
    }
}

QJsonObject worldTests(const QDir& output) {
    const auto hardware = adapter();
    const QJsonObject settings{{"animate", false}, {"interactive", true}, {"shadows", true}, {"ibl", true},
                               {"yaw", 0.45},      {"pitch", .25},        {"distance", 4.}};
    const auto render = [&](const QJsonObject& scene, QJsonObject options = {}) {
        for (auto item = settings.begin(); item != settings.end(); ++item) {
            if (!options.contains(item.key())) {
                options[item.key()] = item.value();
            }
        }
        options["world"] = scene;
        auto engine = std::make_unique<Engine>(512, 512, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart,
                                               192ull << 20, "builtin:container", "", options);
        engine->render(0);
        return engine;
    };
    const auto description = cd::scene3d::builtinWorld("shared");
    auto shared = render(description);
    const auto sharedImage = capture(*shared);
    require(sharedImage.save(output.filePath("shared-scene.png")), "Shared-scene capture failed");
    require(shared->frameInformation().value("world").toObject().value("entities").toArray().size() == 4,
            "Shared-scene instances were not independently imported");
    shared->worldCommand({{"type", "pose"},
                          {"id", "sphere"},
                          {"position", QJsonArray{-.9, 0, .4}},
                          {"rotation", QJsonArray{0, 0, 0, 1}},
                          {"scale", QJsonArray{.5, .5, .5}}});
    shared->render(0);
    require(different(sharedImage, capture(*shared)) > 100, "Shared entity pose/scale command did not change geometry");
    shared->worldCommand({{"type", "reset"}});
    shared->render(0);
    require(different(sharedImage, capture(*shared)) == 0, "Shared entity reset did not restore the original manifest");
    shared.reset();
    auto reversed = description;
    const auto entities = description.value("entities").toArray();
    QJsonArray reverse;
    for (qsizetype index = entities.size(); index > 0; --index) {
        reverse.append(entities[index - 1]);
    }
    reversed["entities"] = reverse;
    auto reordered = render(reversed);
    const auto orderDifference = different(sharedImage, capture(*reordered));
    reordered.reset();
    require(orderDifference == 0, "Shared depth/transparent sorting changed with entity submission order");
    auto noCasters = description;
    QJsonArray nonCasting;
    for (const auto& value : entities) {
        auto entity = value.toObject();
        if (entity.value("id") != "floor") {
            entity["castsShadow"] = false;
        }
        nonCasting.append(entity);
    }
    noCasters["entities"] = nonCasting;
    auto unshadowed = render(noCasters);
    const auto shadowDifference = different(sharedImage, capture(*unshadowed));
    unshadowed.reset();
    require(shadowDifference > 100, "Independent shared-scene entities cast no shadow on the receiver");
    auto red = QJsonObject{{"id", "back-red"},
                           {"asset", "builtin:cube"},
                           {"position", QJsonArray{0, 0, 0}},
                           {"material", QJsonObject{{"color", QJsonArray{.95, .1, .1, 1}}, {"metallic", 0.}}}};
    auto blue = QJsonObject{{"id", "front-blue"},
                            {"asset", "builtin:cube"},
                            {"position", QJsonArray{0, 0, .4}},
                            {"material", QJsonObject{{"color", QJsonArray{.1, .25, .95, 1}}, {"metallic", 0.}}}};
    auto overlap = QJsonObject{{"version", 1}, {"entities", QJsonArray{red, blue}}};
    const QJsonObject straight{{"yaw", 0.}, {"pitch", 0.}, {"shadows", false}, {"ibl", false}};
    auto frontBlue = render(overlap, straight);
    const auto blueImage = capture(*frontBlue);
    const auto centerBlue = blueImage.pixel(256, 256);
    require(qBlue(centerBlue) > qRed(centerBlue) + 20, "Shared depth did not occlude the rear red instance");
    frontBlue->input({{"kind", 1}, {"buttons", 1}, {"x", .5}, {"y", .5}});
    frontBlue->render(0);
    require(frontBlue->frameInformation().value("selectedEntity") == "front-blue",
            "Shared picking did not return the closest stable entity ID");
    frontBlue.reset();
    red["position"] = QJsonArray{0, 0, .4};
    blue["position"] = QJsonArray{0, 0, 0};
    overlap["entities"] = QJsonArray{red, blue};
    auto frontRed = render(overlap, straight);
    const auto centerRed = capture(*frontRed).pixel(256, 256);
    frontRed.reset();
    require(qRed(centerRed) > qBlue(centerRed) + 20, "Shared depth did not follow the moved red instance");
    auto physics = render(cd::scene3d::builtinWorld("physics"));
    const auto initial = physics->frameInformation().value("world").toObject();
    require(physics->needsFrame(), "Active Physics3D bodies did not schedule frames without model animation");
    int settledFrame = 0;
    for (int frame = 1; frame <= 3600; ++frame) {
        physics->render(0, frame / 60.);
        settledFrame = frame;
        if (!physics->needsFrame()) {
            break;
        }
    }
    const auto settled = physics->frameInformation().value("world").toObject();
    const auto physical = settled.value("physics").toObject();
    QFile physicsState(output.filePath("physics-state.json"));
    require(physicsState.open(QIODevice::WriteOnly | QIODevice::Truncate), "Cannot write Physics3D diagnostics");
    physicsState.write(QJsonDocument(settled).toJson());
    physicsState.close();
    require(physical.value("contacts").toDouble() >= 5 && physical.value("steps").toDouble() >= 60,
            "Physics3D fixed-step simulation produced no collision contacts");
    require(!physics->needsFrame(), "Physics3D bodies did not naturally sleep after settling");
    for (const auto& value : settled.value("entities").toArray()) {
        const auto entity = value.toObject();
        if (entity.value("id").toString().startsWith("ball-")) {
            require(entity.value("position").toArray()[1].toDouble() >= -.75,
                    "A Physics3D ball passed through the floor");
        }
    }
    require(capture(*physics).save(output.filePath("physics-settled.png")), "Physics3D capture failed");
    physics->worldCommand({{"type", "pose"},
                           {"id", "floor"},
                           {"position", QJsonArray{0, -1.2, 0}},
                           {"rotation", QJsonArray{0, 0, 0, 1}}});
    require(physics->needsFrame(), "Moving a static collision proxy did not wake sleeping bodies");
    physics->worldCommand({{"type", "impulse"}, {"id", "ball-0"}, {"value", QJsonArray{0, 2, .5}}});
    require(physics->needsFrame(), "Physics3D impulse did not wake a sleeping body");
    for (int frame = settledFrame + 1; frame <= settledFrame + 60; ++frame) {
        physics->render(0, frame / 60.);
    }
    const auto awake = physics->frameInformation().value("world").toObject();
    physics.reset();
    auto hinged = cd::scene3d::builtinWorld("physics");
    auto pendulum = QJsonObject{{"id", "pendulum"},
                                {"asset", "builtin:cube"},
                                {"position", QJsonArray{0, .5, 0}},
                                {"scale", QJsonArray{.2, 1, .2}},
                                {"body", QJsonObject{{"shape", "box"},
                                                     {"motion", "dynamic"},
                                                     {"size", QJsonArray{.2, 1, .2}},
                                                     {"angularVelocity", QJsonArray{0, 0, 2}}}}};
    hinged["entities"] = QJsonArray{pendulum};
    hinged["constraints"] = QJsonArray{QJsonObject{{"type", "hinge"},
                                                   {"bodyA", "pendulum"},
                                                   {"anchor", QJsonArray{0, 1, 0}},
                                                   {"axis", QJsonArray{0, 0, 1}},
                                                   {"minAngle", -1.2},
                                                   {"maxAngle", 1.2}}};
    auto joint = render(hinged);
    for (int frame = 1; frame <= 240; ++frame) {
        joint->render(0, frame / 60.);
    }
    const auto jointState = joint->frameInformation().value("world").toObject();
    require(jointState.value("physics").toObject().value("constraints").toInt() == 1,
            "Physics3D hinge was not installed");
    const auto pose = jointState.value("entities").toArray()[0].toObject();
    const auto position = pose.value("position").toArray(), quaternion = pose.value("rotation").toArray();
    const double x = quaternion[0].toDouble(), y = quaternion[1].toDouble();
    const double z = quaternion[2].toDouble(), w = quaternion[3].toDouble();
    const double errorX = position[0].toDouble() + x * y - z * w;
    const double errorY = position[1].toDouble() + .5 * (1 - 2 * (x * x + z * z)) - 1;
    const double errorZ = position[2].toDouble() + y * z + x * w;
    const double anchorError = std::sqrt(errorX * errorX + errorY * errorY + errorZ * errorZ);
    require(anchorError < .04 && std::abs(position[0].toDouble()) > .01,
            "Physics3D hinge lost its anchor or did not swing");
    joint.reset();
    auto restore = render(cd::scene3d::builtinWorld("physics"), {{"worldState", settled}, {"paused", true}});
    const auto restored = restore->frameInformation().value("world").toObject();
    require(restored.value("entities").toArray()[1].toObject().value("position") ==
                settled.value("entities").toArray()[1].toObject().value("position"),
            "Physics checkpoint lost its pose");
    restore->worldCommand({{"type", "reset"}});
    restore->render(0);
    const auto reset = restore->frameInformation().value("world").toObject();
    require(reset.value("entities").toArray()[1].toObject().value("position") ==
                initial.value("entities").toArray()[1].toObject().value("position"),
            "Reset used checkpoint instead of original baseline");
    restore.reset();
    auto tethered = hinged;
    auto moving = pendulum;
    auto body = moving.value("body").toObject();
    body["velocity"] = QJsonArray{1, 0, 0};
    moving["body"] = body;
    tethered["entities"] = QJsonArray{moving};
    tethered["constraints"] = QJsonArray{QJsonObject{{"type", "distance"},
                                                     {"bodyA", "pendulum"},
                                                     {"anchor", QJsonArray{0, .5, 0}},
                                                     {"anchorB", QJsonArray{0, 1.5, 0}},
                                                     {"minDistance", 1.},
                                                     {"maxDistance", 1.}}};
    auto tether = render(tethered);
    for (int frame = 1; frame <= 240; ++frame) {
        tether->render(0, frame / 60.);
    }
    const auto tetherState = tether->frameInformation().value("world").toObject();
    const auto point = tetherState.value("entities").toArray()[0].toObject().value("position").toArray();
    const auto length = std::sqrt(std::pow(point[0].toDouble(), 2) + std::pow(point[1].toDouble() - 1.5, 2) +
                                  std::pow(point[2].toDouble(), 2));
    require(std::abs(length - 1) < .03, "Physics distance constraint lost its anchors");
    tether.reset();
    body["motion"] = "kinematic";
    body["angularVelocity"] = QJsonArray{0, 0, 0};
    body["velocity"] = QJsonArray{0, 0, 0};
    moving["body"] = body;
    tethered["entities"] = QJsonArray{moving};
    tethered.remove("constraints");
    auto kinematic = render(tethered);
    kinematic->worldCommand({{"type", "velocity"}, {"id", "pendulum"}, {"value", QJsonArray{.5, 0, 0}}});
    for (int frame = 1; frame <= 120; ++frame) {
        kinematic->render(0, frame / 60.);
    }
    const auto kinematicState = kinematic->frameInformation().value("world").toObject();
    require(
        std::abs(kinematicState.value("entities").toArray()[0].toObject().value("position").toArray()[0].toDouble() -
                 1) < .06,
        "Kinematic velocity did not update the real 3D body");
    kinematic.reset();
    unsigned rejected = 0;
    const auto reject = [&](const QJsonObject& invalid) {
        const auto bytes = QJsonDocument(invalid).toJson(QJsonDocument::Compact);
        try {
            cd::scene3d::parseWorldConfiguration(bytes.constData(), uint32_t(bytes.size()), output.absolutePath());
        } catch (const std::invalid_argument&) {
            ++rejected;
        }
    };
    auto invalid = description;
    auto invalidEntities = entities;
    invalidEntities.append(entities[0]);
    invalid["entities"] = invalidEntities;
    reject(invalid);
    invalid = description;
    invalidEntities = entities;
    auto parentA = entities[0].toObject(), parentB = entities[1].toObject();
    parentA["parent"] = parentB.value("id");
    parentB["parent"] = parentA.value("id");
    invalidEntities[0] = parentA;
    invalidEntities[1] = parentB;
    invalid["entities"] = invalidEntities;
    reject(invalid);
    invalid["entities"] = QJsonArray{};
    reject(invalid);
    invalidEntities = {};
    for (int index = 0; index < 33; ++index) {
        auto entity = entities[0].toObject();
        entity["id"] = QString::number(index);
        invalidEntities.append(entity);
    }
    invalid["entities"] = invalidEntities;
    reject(invalid);
    require(rejected == 4, "World protocol accepted invalid identities, cycles or entity budgets");
    const QJsonObject animated{{"version", 1},
                               {"entities", QJsonArray{QJsonObject{{"id", "skinned"},
                                                                   {"asset", "builtin:skin"},
                                                                   {"position", QJsonArray{-.7, 0, 0}},
                                                                   {"scale", QJsonArray{.6, .6, .6}}},
                                                       QJsonObject{{"id", "morphed"},
                                                                   {"asset", "builtin:morph"},
                                                                   {"position", QJsonArray{.7, 0, 0}},
                                                                   {"scale", QJsonArray{.6, .6, .6}}}}}};
    auto animation = render(animated, {{"animate", true}});
    const auto animationBefore = capture(*animation);
    animation->render(.6);
    const auto animationDifference = different(animationBefore, capture(*animation));
    require(animationDifference > 100, "Shared skin/morph resources lost their animation index remapping");
    animation.reset();
    QJsonArray maximumEntities, maximumConstraints;
    for (int index = 0; index < 32; ++index) {
        const auto id = QString("body-%1").arg(index);
        const QJsonArray center{(index % 8 - 3.5) * .3, .5, (index / 8 - 1.5) * .3};
        maximumEntities.append(QJsonObject{
            {"id", id},
            {"asset", "builtin:cube"},
            {"position", center},
            {"scale", QJsonArray{.2, .2, .2}},
            {"body", QJsonObject{{"motion", "dynamic"}, {"shape", "box"}, {"size", QJsonArray{.2, .2, .2}}}}});
        for (int repeat = 0; repeat < 2; ++repeat) {
            maximumConstraints.append(QJsonObject{{"type", "distance"},
                                                  {"bodyA", id},
                                                  {"anchor", center},
                                                  {"anchorB", QJsonArray{center[0], 1.5, center[2]}},
                                                  {"minDistance", 1.},
                                                  {"maxDistance", 1.}});
        }
    }
    auto maximum = render({{"version", 1}, {"entities", maximumEntities}, {"constraints", maximumConstraints}});
    for (int frame = 1; frame <= 60; ++frame) {
        maximum->render(0, frame / 60.);
    }
    const auto maximumState = maximum->frameInformation().value("world").toObject();
    require(maximumState.value("entities").toArray().size() == 32 &&
                maximumState.value("physics").toObject().value("constraints").toInt() == 64,
            "Advertised 32-body / 64-constraint world capacity failed");
    return {{"submission_order_changed_pixels", int(orderDifference)},
            {"cross_shadow_changed_pixels", int(shadowDifference)},
            {"closest_entity", "front-blue"},
            {"physics_initial", initial},
            {"settle_seconds", settledFrame / 60.},
            {"physics_settled", settled},
            {"physics_woken", awake},
            {"hinge", jointState},
            {"hinge_anchor_error", anchorError},
            {"distance_constraint_length", length},
            {"kinematic", kinematicState},
            {"checkpoint_reset", true},
            {"shared_skin_morph_changed_pixels", int(animationDifference)},
            {"maximum_capacity", maximumState.value("physics")},
            {"rejected_configurations", int(rejected)}};
}

QJsonObject engineTests(const QDir& output) {
    const auto hardware = adapter();
    QJsonObject report;
    for (const auto& name : {QString("orbit"), QString("skin"), QString("morph")}) {
        QJsonObject options{{"diagnostics", true}, {"animate", true}, {"shadows", true}, {"ibl", true}};
        Engine engine(512, 512, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull * 1024 * 1024,
                      "builtin:" + name, output.filePath(name + "-pipeline.bin"), options);
        engine.render(0);
        const auto first = capture(engine);
        const auto coverage = alpha(first);
        require(first.save(output.filePath(name + ".png")), "Could not save scene output");
        engine.render(0.6);
        const auto moved = capture(engine);
        const auto animation = different(first, moved);
        require(animation > 100, "The scene animation did not deform or move real geometry");
        require(moved.save(output.filePath(name + "-animated.png")), "Could not save animated output");
        engine.input({{"kind", 1}, {"x", 0.5}, {"y", 0.5}, {"buttons", 1}});
        engine.render(0);
        require(engine.information().value("selectedNode").toInt(-1) >= 0, "Geometry ray picking failed");
        engine.input({{"kind", 6}, {"x", 0.5}, {"y", 0.5}});
        options["shadows"] = false;
        engine.configure(options);
        engine.render(0);
        const auto withoutShadow = capture(engine);
        const auto shadow = different(first, withoutShadow);
        require(shadow > 100, "Directional shadows did not affect the geometric scene");
        options["ibl"] = false;
        engine.configure(options);
        engine.render(0);
        const auto withoutIbl = capture(engine);
        const auto environment = different(withoutShadow, withoutIbl);
        require(environment > 100, "PBR image-based lighting did not affect the scene");
        engine.saveCache();
        report[name] = QJsonObject{{"information", engine.information()},
                                   {"alpha", coverage},
                                   {"animation_changed_pixels", int(animation)},
                                   {"shadow_changed_pixels", int(shadow)},
                                   {"ibl_changed_pixels", int(environment)}};
    }
    return report;
}

uint64_t counter(const QJsonObject& data, const char* key) {
    return data.value(key).toVariant().toULongLong();
}

struct HostDevice {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;

    HostDevice() {
        D3D_FEATURE_LEVEL level{};
        const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0};
        require(
            SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        levels, 1, D3D11_SDK_VERSION, &device, &level, &context)),
            "Test host GPU unavailable");
    }
};

template <class Predicate, class Tick>
void until(Predicate predicate, Tick tick, int milliseconds, const char* error) {
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        require(clock.elapsed() < milliseconds, error);
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void pump(int milliseconds) {
    QElapsedTimer clock;
    clock.start();
    until(
        [&] {
            return clock.elapsed() >= milliseconds;
        },
        [] {
        },
        milliseconds + 1000, "Event pump timed out");
}

QJsonArray concurrentSessions(HostDevice& gpu, const QJsonObject& options) {
    using cd::scene3d::Session;
    QJsonArray admissionResults;
    std::vector<std::unique_ptr<Session>> simultaneous;
    for (int i = 0; i < 6; ++i) {
        auto next = std::make_unique<Session>();
        next->configure(i >= 4 ? "builtin:audio-waves" : "builtin:orbit", options);
        simultaneous.push_back(std::move(next));
    }
    until(
        [&] {
            return std::all_of(simultaneous.begin(), simultaneous.end(), [](const auto& value) {
                return value->snapshot().value("state").toInt() == 3 || counter(value->snapshot(), "frames") > 0;
            });
        },
        [&] {
            for (const auto& value : simultaneous) {
                value->texture(gpu.device.Get(), gpu.context.Get(), {256, 256});
            }
        },
        25000, "Concurrent scene admission did not settle");
    unsigned admitted = 0, rejected = 0;
    for (const auto& value : simultaneous) {
        const auto data = value->snapshot();
        admitted += data.value("state").toInt() == 2;
        rejected += data.value("state").toInt() == 3;
        admissionResults.append(data);
        value->stop();
    }
    require(admitted == simultaneous.size() && !rejected,
            "Concurrent Scene3D instances did not all render on the test adapter");
    simultaneous.clear();
    pump(500);
    return admissionResults;
}

QJsonObject sessionTests(const QDir& output) {
    using cd::scene3d::Session;
    HostDevice gpu;
    Session scene;
    QJsonObject options{{"fps", 30},
                        {"animate", false},
                        {"interactive", true},
                        {"shadows", true},
                        {"ibl", true},
                        {"diagnostics", true},
                        {"instanceId", "runtime-validation"}};
    scene.configure("builtin:orbit", options);
    QSize size(256, 256);
    auto tick = [&] {
        scene.texture(gpu.device.Get(), gpu.context.Get(), size);
    };
    auto frame = [&](uint64_t previous = 0) {
        until(
            [&] {
                return counter(scene.snapshot(), "frames") > previous || scene.snapshot().value("state").toInt() == 3;
            },
            tick, 25000, "Scene worker produced no GPU frame");
        require(scene.snapshot().value("state").toInt() == 2, qPrintable(scene.snapshot().value("message").toString()));
    };
    frame();
    const auto initial = scene.snapshot();
    const auto staticFrames = counter(initial, "frames");
    pump(60000);
    tick();
    require(counter(scene.snapshot(), "frames") == staticFrames, "A static scene kept rendering");
    require(scene.snapshot().value("activeTimers").toInt(-1) == 0, "A static scene retained a polling timer");
    scene.input({{"kind", 1}, {"buttons", 1}, {"x", .5}, {"y", .5}, {"inputSequence", "1"}});
    for (int i = 2; i <= 1000; ++i) {
        scene.input(
            {{"kind", 0}, {"buttons", 1}, {"x", .5 + i / 5000.}, {"y", .5}, {"inputSequence", QString::number(i)}});
    }
    scene.input({{"kind", 2}, {"x", .7}, {"y", .5}, {"inputSequence", "1001"}});
    until(
        [&] {
            return counter(scene.snapshot(), "inputSequence") == 1001;
        },
        tick, 5000, "Coalesced input was lost");
    require(scene.snapshot().value("selectedNode").toInt(-1) >= 0, "Worker ray picking failed");
    const auto epoch = counter(scene.snapshot(), "epoch");
    const auto prior = counter(scene.snapshot(), "frames");
    size = {384, 256};
    tick();
    frame(prior);
    require(counter(scene.snapshot(), "epoch") > epoch, "Resize did not create a fresh GPU epoch");
    const auto resized = scene.snapshot();
    scene.setPaused(true);
    pump(4300);
    require(scene.snapshot().value("pid").toInt() == 0 && counter(scene.snapshot(), "hostGpuBytes") == 0,
            "Hidden scene retained its worker or GPU pool");
    scene.setPaused(false);
    tick();
    frame(counter(resized, "frames"));
    require(std::abs(scene.snapshot().value("yaw").toDouble() - resized.value("yaw").toDouble()) < .001,
            "Visibility restart lost the camera");
    scene.configure(output.filePath("missing-model.glb"), options);
    until(
        [&] {
            return scene.snapshot().value("state").toInt() == 3;
        },
        tick, 25000, "Invalid model did not fail");
    scene.configure("builtin:orbit", options);
    frame(counter(scene.snapshot(), "frames"));
    const auto recovered = scene.snapshot();
    scene.stop();
    pump(200);
    const auto admissionResults = concurrentSessions(gpu, options);
    QJsonArray faults;
    for (const auto* fault : {"crash", "hang", "owned-crash", "owned-hang", "device-loss"}) {
        Session broken;
        broken.workerOverride = QCoreApplication::applicationDirPath() + "/cd_scene3d_fault_worker.exe";
        broken.injectedFault = fault;
        broken.configure("builtin:physics", options);
        QElapsedTimer clock;
        clock.start();
        until(
            [&] {
                return broken.snapshot().value("state").toInt() == 3;
            },
            [&] {
                broken.texture(gpu.device.Get(), gpu.context.Get(), {256, 256});
            },
            25000, "Owned worker fault was not contained");
        faults.append(QJsonObject{
            {"fault", fault}, {"milliseconds", clock.elapsed()}, {"message", broken.snapshot().value("message")}});
        broken.stop();
        pump(100);
    }
    // Lifecycle iteration uses the actual worker, pool handoff and asynchronous supervisor destruction.
    for (int i = 0; i < 6; ++i) {
        Session temporary;
        temporary.configure(i % 2 ? "builtin:morph" : "builtin:skin", options);
        until(
            [&] {
                return counter(temporary.snapshot(), "frames") > 0 || temporary.snapshot().value("state").toInt() == 3;
            },
            [&] {
                temporary.texture(gpu.device.Get(), gpu.context.Get(), {192, 192});
            },
            25000, "Lifecycle load timed out");
        require(temporary.snapshot().value("state").toInt() == 2,
                qPrintable(temporary.snapshot().value("message").toString()));
        temporary.stop();
        pump(100);
    }
    return {{"initial", initial},
            {"recovered", recovered},
            {"faults", faults},
            {"lifecycle_iterations", 6},
            {"admission", admissionResults},
            {"static_frames", QString::number(staticFrames)},
            {"coalesced_input_events", 1001}};
}

QJsonObject worldFailureTests(const QDir& output) {
    HostDevice gpu;
    cd::scene3d::Session healthy;
    const QJsonObject options{{"fps", 30}, {"animate", false}, {"interactive", true}, {"shadows", true}, {"ibl", true}};
    healthy.configure("builtin:shared", options);
    const auto adopt = [&](cd::scene3d::Session& scene) {
        scene.texture(gpu.device.Get(), gpu.context.Get(), {256, 256});
        gpu.context->Flush();
    };
    until(
        [&] {
            return counter(healthy.snapshot(), "frames") > 0 || healthy.state() == 3;
        },
        [&] {
            adopt(healthy);
        },
        25000, "Healthy shared container did not load");
    require(healthy.state() == 2, "Healthy shared container failed");
    QJsonArray failures;
    unsigned sequence = 0;
    for (const auto* fault : {"missing-entity", "owned-crash", "owned-hang", "device-loss"}) {
        cd::scene3d::Session broken;
        auto configuration = options;
        if (QString::fromLatin1(fault) == "missing-entity") {
            auto world = cd::scene3d::builtinWorld("shared");
            auto entities = world.value("entities").toArray();
            auto entity = entities[1].toObject();
            entity["asset"] = output.filePath("missing-entity.glb");
            entities[1] = entity;
            world["entities"] = entities;
            configuration["world"] = world;
        } else {
            broken.workerOverride = QCoreApplication::applicationDirPath() + "/cd_scene3d_fault_worker.exe";
            broken.injectedFault = fault;
        }
        broken.configure("builtin:physics", configuration);
        until(
            [&] {
                return broken.state() == 3;
            },
            [&] {
                adopt(broken);
                adopt(healthy);
            },
            25000, "World worker failure escaped its bounded deadline");
        const auto previous = counter(healthy.snapshot(), "frames");
        healthy.input(
            {{"kind", 4}, {"wheel", 120}, {"x", .5}, {"y", .5}, {"inputSequence", QString::number(++sequence)}});
        until(
            [&] {
                return counter(healthy.snapshot(), "frames") > previous || healthy.state() == 3;
            },
            [&] {
                adopt(healthy);
            },
            3000, "Other shared container stopped responding after a world failure");
        require(healthy.state() == 2 &&
                    healthy.snapshot().value("world").toObject().value("entities").toArray().size() == 4,
                "A failed container damaged an independent shared world");
        failures.append(QJsonObject{{"fault", fault},
                                    {"message", broken.snapshot().value("message")},
                                    {"survivor_frames", double(counter(healthy.snapshot(), "frames"))}});
        broken.stop();
        pump(200);
    }
    healthy.stop();
    pump(200);
    return {{"container_faults", failures}, {"independent_survivor", true}};
}

QJsonObject worldSessionTests() {
    HostDevice gpu;
    cd::scene3d::Session scene;
    QJsonObject options{{"fps", 30}, {"animate", false}, {"interactive", true}, {"shadows", true}, {"ibl", true}};
    scene.configure("builtin:physics", options);
    const auto tick = [&] {
        scene.texture(gpu.device.Get(), gpu.context.Get(), {256, 256});
        gpu.context->Flush();
    };
    until(
        [&] {
            return counter(scene.snapshot(), "frames") > 0 || scene.state() == 3;
        },
        tick, 25000, "Physics worker loading timed out");
    require(scene.state() == 2, qPrintable(scene.snapshot().value("message").toString()));
    QElapsedTimer settling;
    settling.start();
    until(
        [&] {
            return !scene.snapshot().value("world").toObject().value("physics").toObject().value("active").toBool(
                       true) ||
                   scene.state() == 3;
        },
        tick, 90000, "Real-time Physics3D world did not naturally sleep");
    require(scene.state() == 2, "Sleeping Physics3D worker failed");
    tick();
    const auto resting = scene.snapshot();
    const auto settledMilliseconds = settling.elapsed();
    pump(60000);
    tick();
    const auto idle = scene.snapshot();
    require(counter(idle, "frames") == counter(resting, "frames") && idle.value("activeTimers").toInt(-1) == 0,
            "Sleeping physics retained a rendering/polling timer during 60-second observation");
    scene.input({{"kind", 4}, {"wheel", 120}, {"x", .5}, {"y", .5}, {"inputSequence", "1"}});
    until(
        [&] {
            return counter(scene.snapshot(), "inputSequence") >= 1;
        },
        tick, 3000, "Idle camera input was lost");
    const auto physicsBefore = idle.value("world").toObject().value("physics").toObject();
    const auto physicsAfter = scene.snapshot().value("world").toObject().value("physics").toObject();
    require(physicsBefore.value("steps") == physicsAfter.value("steps") &&
                physicsBefore.value("dropped_steps") == physicsAfter.value("dropped_steps"),
            "A camera move advanced an idle solver or counted sleeping time as dropped steps");
    scene.worldCommand({{"type", "impulse"}, {"id", "floor"}, {"value", QJsonArray{0, 1, 0}}}, 2);
    until(
        [&] {
            return scene.snapshot().contains("worldCommandError");
        },
        tick, 3000, "Rejected world command was not reported");
    require(scene.state() == 2, "Rejected world command destroyed a healthy container");
    scene.worldCommand({{"type", "impulse"}, {"id", "ball-0"}, {"value", QJsonArray{0, 2, .5}}}, 3);
    until(
        [&] {
            return counter(scene.snapshot(), "inputSequence") >= 2 &&
                   counter(scene.snapshot(), "frames") > counter(idle, "frames");
        },
        tick, 3000, "Physics command did not wake the retained worker");
    options["paused"] = true;
    scene.configure("builtin:physics", options);
    const auto prior = counter(scene.snapshot(), "frames");
    until(
        [&] {
            return counter(scene.snapshot(), "frames") > prior;
        },
        tick, 3000, "Physics pause was not adopted");
    const auto paused = scene.snapshot();
    scene.setPaused(true);
    pump(4300);
    require(counter(scene.snapshot(), "pid") == 0 && counter(scene.snapshot(), "hostGpuBytes") == 0,
            "Hidden world retained worker/GPU resources");
    scene.setPaused(false);
    until(
        [&] {
            return counter(scene.snapshot(), "frames") > counter(paused, "frames") || scene.state() == 3;
        },
        tick, 25000, "Physics visibility restoration timed out");
    require(scene.state() == 2 && scene.snapshot().value("world").toObject().value("entities") ==
                                      paused.value("world").toObject().value("entities"),
            "Hidden recovery lost authoritative body poses or velocities");
    const auto recovered = scene.snapshot();
    scene.stop();
    pump(200);
    return {{"idle_observation_seconds", 60},
            {"settled_after_ms", settledMilliseconds},
            {"resting", resting},
            {"idle", idle},
            {"recovered", recovered},
            {"command_rejection_isolated", true}};
}

QJsonObject benchmarkTests(bool fountain = false) {
    HostDevice gpu;
    QJsonArray runs;
    for (int fps : {30, 60}) {
        cd::scene3d::Session scene;
        scene.configure(fountain ? "builtin:fountain" : "builtin:orbit", {{"fps", fps},
                                                                          {"animate", true},
                                                                          {"shadows", true},
                                                                          {"ibl", true},
                                                                          {"diagnostics", true},
                                                                          {"interactive", true},
                                                                          {"yaw", fountain ? .4 : .45},
                                                                          {"pitch", fountain ? .48 : .25},
                                                                          {"distance", fountain ? 3.7 : 4.},
                                                                          {"instanceId", "benchmark-validation"}});
        until(
            [&] {
                return counter(scene.snapshot(), "frames") > 0 || scene.snapshot().value("state").toInt() == 3;
            },
            [&] {
                scene.texture(gpu.device.Get(), gpu.context.Get(), fountain ? QSize{480, 600} : QSize{512, 512});
            },
            25000, "Benchmark load timed out");
        require(scene.snapshot().value("state").toInt() == 2, "Benchmark worker failed");
        QElapsedTimer clock;
        clock.start();
        const auto initial = counter(scene.snapshot(), "frames");
        std::vector<double> cpu, gpuTimes;
        uint64_t observed = initial;
        uint64_t gpuSamples = 0;
        double maximumHost = 0;
        qint64 lastAudio = -100;
        uint64_t inputSequence = 0;
        until(
            [&] {
                return clock.elapsed() >= 3500;
            },
            [&] {
                QElapsedTimer host;
                host.start();
                scene.texture(gpu.device.Get(), gpu.context.Get(), fountain ? QSize{480, 600} : QSize{512, 512});
                maximumHost = std::max(maximumHost, host.nsecsElapsed() / 1e6);
                if (fountain && clock.elapsed() - lastAudio >= 33) {
                    QJsonArray bands;
                    for (int band = 0; band < 63; ++band) {
                        bands.append(.25 + .15 * std::sin(clock.elapsed() * .002 + band * .2));
                    }
                    scene.worldCommand({{"type", "fountain"}, {"bands", bands}}, ++inputSequence);
                    lastAudio = clock.elapsed();
                }
                const auto data = scene.snapshot();
                if (counter(data, "frames") != observed) {
                    observed = counter(data, "frames");
                    if (data.value("cpuMs").toDouble(-1) >= 0) {
                        cpu.push_back(data.value("cpuMs").toDouble());
                    }
                    if (counter(data, "gpuSamples") > gpuSamples && data.value("gpuMs").toDouble(-1) >= 0) {
                        gpuTimes.push_back(data.value("gpuMs").toDouble());
                        gpuSamples = counter(data, "gpuSamples");
                    }
                }
            },
            5000, "Benchmark loop timed out");
        const auto median = [](std::vector<double> values) {
            if (values.empty()) {
                return -1.;
            }
            std::sort(values.begin(), values.end());
            return values[values.size() / 2];
        };
        const auto frames = counter(scene.snapshot(), "frames") - initial;
        require(frames > 30 && !gpuTimes.empty(), "Benchmark did not obtain GPU timestamps");
        if (fountain) {
            const double actual = frames * 1000. / clock.elapsed();
            require(actual >= fps * .85 && actual <= fps * 1.15,
                    "Fountain spectrum commands changed the requested frame cadence");
            const auto effect = scene.snapshot().value("fountain").toObject();
            require(effect.value("particles").toInt() > 100 && effect.value("musicLevel").toDouble() > .1 &&
                        !scene.snapshot().contains("worldCommandError"),
                    "Fountain audio command did not reach the active worker");
        }
        runs.append(QJsonObject{{"requested_fps", fps},
                                {"frames", int(frames)},
                                {"actual_fps", frames * 1000. / clock.elapsed()},
                                {"cpu_submit_median_ms", median(cpu)},
                                {"gpu_timestamp_median_ms", median(gpuTimes)},
                                {"host_max_submit_ms", maximumHost},
                                {"status", scene.snapshot()}});
        if (fountain) {
            scene.configure(
                "builtin:fountain",
                {{"fps", fps}, {"animate", true}, {"paused", true}, {"yaw", .4}, {"pitch", .48}, {"distance", 3.7}});
            const auto tick = [&] {
                scene.texture(gpu.device.Get(), gpu.context.Get(), {480, 600});
            };
            pump(200);
            tick();
            pump(200);
            tick();
            const auto pausedFrames = counter(scene.snapshot(), "frames");
            pump(500);
            tick();
            require(counter(scene.snapshot(), "frames") == pausedFrames, "Paused fountain worker continued rendering");
        }
        scene.stop();
        pump(250);
    }
    return {{"runs", runs},
            {"note",
             "GPU timestamp query measures worker GPU commands; CPU submission and host handoff are separate. Not GPU "
             "utilization or driver VRAM."}};
}

QJsonObject lifecycleTests(unsigned cycles) {
    require(cycles >= 20 && cycles <= 10000, "Lifecycle count must be 20..10000");
    HostDevice gpu;
    DWORD initialHandles = 0, finalHandles = 0;
    PROCESS_MEMORY_COUNTERS_EX initial{}, final{};
    QElapsedTimer duration;
    duration.start();
    for (int index = -20; index < int(cycles); ++index) {
        cd::scene3d::Session scene;
        constexpr const char* assets[]{"builtin:skin", "builtin:morph", "builtin:orbit", "builtin:shared",
                                       "builtin:physics"};
        scene.configure(assets[(index + 20) % 5], {{"fps", 30},
                                                   {"animate", false},
                                                   {"shadows", true},
                                                   {"ibl", true},
                                                   {"instanceId", "lifecycle-validation"}});
        until(
            [&] {
                return counter(scene.snapshot(), "frames") > 0 || scene.snapshot().value("state").toInt() == 3;
            },
            [&] {
                scene.texture(gpu.device.Get(), gpu.context.Get(), {192, 192});
            },
            25000, "Lifecycle first frame timed out");
        require(scene.snapshot().value("state").toInt() == 2, qPrintable(scene.snapshot().value("message").toString()));
        gpu.context->Flush();
        scene.stop();
        pump(100);
        if (index == -1) {
            GetProcessHandleCount(GetCurrentProcess(), &initialHandles);
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&initial),
                                 sizeof(initial));
        }
    }
    pump(500);
    GetProcessHandleCount(GetCurrentProcess(), &finalHandles);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&final), sizeof(final));
    require(finalHandles <= initialHandles + 8, "Lifecycle leaked host handles");
    require(final.PrivateUsage <= initial.PrivateUsage + std::max<SIZE_T>(16ull << 20, initial.PrivateUsage / 20),
            "Lifecycle exceeded the warmed host memory growth budget");
    return {{"cycles", int(cycles)},
            {"warmup_cycles", 20},
            {"milliseconds", duration.elapsed()},
            {"handles_before", int(initialHandles)},
            {"handles_after", int(finalHandles)},
            {"private_before", QString::number(initial.PrivateUsage)},
            {"private_after", QString::number(final.PrivateUsage)}};
}

}  // namespace

QJsonObject fountainTests(const QDir& output) {
    const auto hardware = adapter();
    QJsonObject options{{"animate", true}, {"speed", 1},      {"fps", 30},          {"yaw", .4},
                        {"pitch", .48},    {"distance", 3.7}, {"diagnostics", true}};
    Engine engine(640, 800, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                  "builtin:fountain", output.filePath("cache"), options);
    QJsonArray silence;
    for (int i = 0; i < 63; ++i) {
        silence.append(0);
    }
    QJsonObject command{{"type", "fountain"}, {"bands", silence}, {"light", false}, {"colored", true}};
    engine.worldCommand(command);
    for (int i = 0; i < 90; ++i) {
        engine.render(i / 30.);
    }
    const auto dark = capture(engine);
    require(dark.save(output.filePath("fountain-dark.png")), "Cannot write fountain capture");
    const auto alphaStats = alpha(dark);
    command["light"] = true;
    engine.worldCommand(command);
    engine.render(3);
    const auto light = capture(engine);
    require(light.save(output.filePath("fountain-light.png")) && different(dark, light) > 1000,
            "Fountain light theme did not change its material");
    QJsonArray spectrum;
    for (int i = 0; i < 63; ++i) {
        spectrum.append(i < 8 ? .8 : .3);
    }
    command["bands"] = spectrum;
    command["light"] = false;
    engine.worldCommand(command);
    for (int i = 91; i <= 120; ++i) {
        engine.render(i / 30.);
    }
    const auto music = capture(engine);
    require(music.save(output.filePath("fountain-music.png")), "Cannot write fountain music capture");
    const auto beforeRotation = engine.frameInformation();
    engine.input({{"kind", 1}, {"buttons", 1}, {"x", .4}, {"y", .4}});
    engine.input({{"kind", 0}, {"buttons", 1}, {"x", .6}, {"y", .43}});
    engine.input({{"kind", 2}, {"buttons", 0}, {"x", .6}, {"y", .43}});
    engine.render(4.1);
    require(different(music, capture(engine)) > 1000 &&
                engine.frameInformation().value("yaw") != beforeRotation.value("yaw"),
            "Fountain camera did not rotate the real scene");
    command["camera_mode"] = "fixed";
    command["group_colors"] = false;
    command["colored"] = false;
    command["color"] = QJsonArray{1, .05, .03};
    engine.worldCommand(command);
    for (int i = 124; i < 184; ++i)
        engine.render(i / 30.);
    const auto red = capture(engine);
    command["color"] = QJsonArray{.03, .2, 1};
    engine.worldCommand(command);
    for (int i = 184; i < 244; ++i)
        engine.render(i / 30.);
    require(different(red, capture(engine)) > 1000, "Fountain custom color did not reach visible water");
    double time = 244. / 30;
    QJsonArray patterns;
    for (const auto* pattern :
         {"fan", "arches", "wave", "sweep", "duet", "chase", "blossom", "weave", "orbit", "auto"}) {
        command["pattern"] = pattern;
        command["direction"] = 75;
        command["spread"] = 1.5;
        command["jet_size"] = 2;
        command["nozzle_size"] = 1.5;
        engine.worldCommand(command);
        for (int step = 0; step < 25; ++step)
            engine.render(time += 1. / 30);
        alpha(capture(engine));
        const auto before = engine.frameInformation().value("fountain").toObject().value("nozzleDirections").toArray();
        for (int step = 0; step < 30; ++step) {
            engine.render(time += 1. / 30);
        }
        const auto after = engine.frameInformation().value("fountain").toObject().value("nozzleDirections").toArray();
        double movement = 0;
        require(before.size() == 27 && after.size() == 27, "Nozzle direction diagnostics unavailable");
        for (int nozzle = 0; nozzle < 27; ++nozzle) {
            const auto a = before[nozzle].toArray(), b = after[nozzle].toArray();
            double delta = 0;
            for (int axis = 0; axis < 3; ++axis) {
                delta += std::pow(a[axis].toDouble() - b[axis].toDouble(), 2);
            }
            movement = std::max(movement, std::sqrt(delta));
        }
        require(movement > .08, "Fountain pattern failed to steer its nozzles");
        require(engine.frameInformation().value("fountain").toObject().value("pattern") == pattern,
                "Fountain pattern selection was not applied");
        patterns.append(pattern);
    }
    command["camera_mode"] = "orbit";
    engine.worldCommand(command);
    engine.render(time += 1. / 30);
    const auto initialCamera = engine.frameInformation().value("fountain").toObject().value("cameraYaw").toDouble();
    for (int step = 0; step < 90; ++step)
        engine.render(time += 1. / 30);
    const auto orbitCamera = engine.frameInformation().value("fountain").toObject().value("cameraYaw").toDouble();
    require(std::abs(orbitCamera - initialCamera) > .05, "Orbit camera remained fixed");
    command["camera_mode"] = "fixed";
    engine.worldCommand(command);
    engine.render(time += 1. / 30);
    const auto fixedCamera = engine.frameInformation().value("fountain").toObject().value("cameraYaw");
    for (int step = 0; step < 30; ++step)
        engine.render(time += 1. / 30);
    require(engine.frameInformation().value("fountain").toObject().value("cameraYaw") == fixedCamera,
            "Fixed camera continued automatic orbiting");
    options["paused"] = true;
    engine.configure(options);
    require(!engine.needsFrame(), "Paused fountain still requests continuous frames");
    bool rejected = false;
    command["bands"] = QJsonArray{-1};
    try {
        engine.worldCommand(command);
    } catch (const std::exception&) {
        rejected = true;
    }
    require(rejected, "Invalid fountain spectrum was accepted");
    auto result = engine.information();
    result["alpha"] = alphaStats;
    result["theme_pixels"] = int(different(dark, light));
    result["paused_idle"] = true;
    result["invalid_command_rejected"] = rejected;
    result["patterns"] = patterns;
    result["camera_orbit_verified"] = true;
    result["custom_color_verified"] = true;
    QJsonArray sizes;
    for (const auto size : {QSize{288, 360}, QSize{320, 400}, QSize{352, 440}, QSize{480, 600}}) {
        auto configuration = options;
        configuration["paused"] = false;
        Engine scaled(size.width(), size.height(), hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart,
                      192ull << 20, "builtin:fountain", output.filePath("cache"), configuration);
        scaled.render(1);
        const auto image = capture(scaled);
        alpha(image);
        require(image.save(output.filePath(QString("fountain-%1x%2.png").arg(size.width()).arg(size.height()))),
                "Cannot save actual-size fountain capture");
        sizes.append(QJsonObject{{"width", size.width()}, {"height", size.height()}, {"safe", true}});
    }
    result["sizes"] = sizes;
    return result;
}

QJsonObject fountainRhythmTests(const QDir& output) {
    const auto hardware = adapter();
    const QJsonObject options{{"animate", true}, {"fps", 60},       {"speed", 1},         {"yaw", .4},
                              {"pitch", .48},    {"distance", 3.7}, {"diagnostics", true}};
    Engine engine(480, 600, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                  "builtin:fountain", output.filePath("cache"), options);
    QJsonArray silent, kick;
    for (int i = 0; i < 63; ++i) {
        const double hz = 20 * std::pow(800., (i + .5) / 63);
        silent.append(0);
        kick.append(hz >= 50 && hz <= 160 ? .06 : 0);
    }
    QJsonObject command{{"type", "fountain"},     {"bands", silent},       {"sample_rate", 48000},
                        {"camera_mode", "fixed"}, {"choreography", false}, {"beat_sync", true}};
    engine.worldCommand(command);
    engine.render(0);
    double peakHeight = 0, troughHeight = 10, maximumPulse = 0, latency = -1;
    for (int frame = 1; frame <= 360; ++frame) {
        const bool pulse = frame >= 30 && frame % 30 < 6;
        if (frame % 2 == 0) {
            command["bands"] = pulse ? kick : silent;
            engine.worldCommand(command);
        }
        engine.render(frame / 60.);
        const auto state = engine.frameInformation().value("fountain").toObject();
        const double height = state.value("centralHeight").toDouble();
        maximumPulse = std::max(maximumPulse, state.value("beatPulse").toDouble());
        if (latency < 0 && state.value("beatCount").toDouble() > 0)
            latency = frame / 60. - .5;
        if (frame > 90 && frame % 30 >= 2 && frame % 30 <= 8)
            peakHeight = std::max(peakHeight, height);
        if (frame > 90 && frame % 30 >= 23 && frame % 30 <= 28)
            troughHeight = std::min(troughHeight, height);
    }
    const auto beats = engine.frameInformation().value("fountain").toObject().value("beatCount").toInt();
    require(beats >= 10 && beats <= 13 && maximumPulse >= .5, "50..160 Hz drum onsets did not drive the fountain");
    require(latency >= 0 && latency <= .05, "Fountain onset response was delayed beyond three simulation frames");
    require(peakHeight > troughHeight * 1.4, "Musical pressure was masked by autonomous choreography");
    command["bands"] = kick;
    for (int frame = 361; frame <= 420; ++frame) {
        if (frame % 2 == 0)
            engine.worldCommand(command);
        engine.render(frame / 60.);
    }
    require(engine.frameInformation().value("fountain").toObject().value("beatCount").toInt() == beats,
            "A held bass tone generated repeated false beats");
    for (int frame = 421; frame <= 510; ++frame)
        engine.render(frame / 60.);
    const auto stopped = engine.frameInformation().value("fountain").toObject();
    require(stopped.value("beatPulse").toDouble() < .01 && stopped.value("bass").toDouble() < .005,
            "Lost audio input retained a stale rhythm pulse");
    QJsonArray cameras;
    for (double distance : {3.7, 8.}) {
        auto cameraOptions = options;
        cameraOptions["distance"] = distance;
        Engine filming(320, 400, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                       "builtin:fountain", output.filePath("cache"), cameraOptions);
        double nearest = 100, farthest = 0, low = 100, high = -100;
        for (int frame = 0; frame <= 360; ++frame) {
            // Slow water must not slow the separate filming clock.
            filming.render(frame / 120., frame / 30.);
            const auto state = filming.frameInformation().value("fountain").toObject();
            nearest = std::min(nearest, state.value("cameraDistance").toDouble());
            farthest = std::max(farthest, state.value("cameraDistance").toDouble());
            low = std::min(low, state.value("cameraPitch").toDouble());
            high = std::max(high, state.value("cameraPitch").toDouble());
        }
        require(farthest - nearest > .35 && high - low > .12, "Filming failed to change both distance and elevation");
        alpha(capture(filming));
        cameras.append(QJsonObject{{"base_distance", distance},
                                   {"nearest", nearest},
                                   {"farthest", farthest},
                                   {"low_pitch", low},
                                   {"high_pitch", high}});
    }
    return {{"detected_beats", beats},       {"first_onset_latency_simulation_seconds", latency},
            {"peak_height", peakHeight},     {"trough_height", troughHeight},
            {"maximum_pulse", maximumPulse}, {"held_tone_no_retrigger", true},
            {"source_loss_cleared", true},   {"camera_ranges", cameras}};
}

QJsonObject waveAlpha(const QImage& image) {
    int visible = 0, invalid = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = image.pixel(x, y);
            visible += qAlpha(pixel) > 0;
            invalid += qRed(pixel) > qAlpha(pixel) || qGreen(pixel) > qAlpha(pixel) || qBlue(pixel) > qAlpha(pixel);
            if (x == 0 || y == 0 || x == image.width() - 1 || y == image.height() - 1)
                require(pixel == 0, "Particle wave clipped its output boundary");
        }
    }
    // A luminous particle field intentionally has no opaque solid surface.
    require(visible > 100 && visible < image.width() * image.height() * .96 && invalid == 0,
            "Wave coverage or premultiplied transparency invalid");
    return {{"visible", visible}, {"invalid", invalid}};
}

QJsonObject audioWaveTests(const QDir& output) {
    const auto hardware = adapter();
    QJsonObject options{{"animate", true}, {"speed", 1},      {"fps", 30},          {"yaw", .65},
                        {"pitch", .18},    {"distance", 3.7}, {"diagnostics", true}};
    Engine engine(640, 400, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                  "builtin:audio-waves", output.filePath("cache"), options);
    QJsonArray silence;
    for (int i = 0; i < 63; ++i)
        silence.append(0);
    QJsonObject command{{"type", "audio-waves"}, {"bands", silence}, {"camera_motion", false}};
    engine.worldCommand(command);
    for (int frame = 0; frame < 60; ++frame)
        engine.render(frame / 60.);
    const auto quiet = capture(engine);
    require(quiet.save(output.filePath("wave-quiet.png")), "Cannot save quiet wave");
    waveAlpha(quiet);
    double maximumPulse = 0;
    for (int frame = 60; frame < 300; ++frame) {
        QJsonArray bands;
        const bool kick = frame % 30 < 6;
        for (int i = 0; i < 63; ++i) {
            const double frequency = 20 * std::pow(800., (i + .5) / 63);
            bands.append(kick && frequency >= 50 && frequency <= 160 ? .075
                         : i > 25                                    ? .008 + .004 * std::sin(i * .9)
                                                                     : 0);
        }
        if (frame % 2 == 0) {
            command["bands"] = bands;
            engine.worldCommand(command);
        }
        engine.render(frame / 60.);
        maximumPulse = std::max(maximumPulse,
                                engine.frameInformation().value("audioWaves").toObject().value("beatPulse").toDouble());
    }
    const auto lively = engine.frameInformation().value("audioWaves").toObject();
    require(lively.value("beatCount").toInt() >= 8 && maximumPulse > .5, "Wave failed to detect bass transients");
    const auto strong = capture(engine);
    require(strong.save(output.filePath("wave-tunnel.png")) && different(quiet, strong) > 500,
            "Music did not reshape the wave geometry");
    waveAlpha(strong);
    require(lively.value("particles").toInt() <= 15360 && lively.value("vertexBufferUploads").toInt() == 0,
            "Wave exceeded its bounded GPU geometry path");
    QJsonArray styles;
    for (const auto* style : {"tunnel", "halo", "vortex"}) {
        command["style"] = style;
        command["flow_gradient"] = false;
        engine.worldCommand(command);
        engine.render(5.1);
        const auto image = capture(engine);
        require(image.save(output.filePath(QString("wave-%1.png").arg(style))), "Cannot save wave style");
        waveAlpha(image);
        command["flow_gradient"] = true;
        command["random_palette"] = false;
        command["gradient_color"] = QJsonArray{1., .45, .71};
        engine.worldCommand(command);
        engine.render(5.1);
        const auto tinted = capture(engine);
        waveAlpha(tinted);
        require(different(image, tinted) > 100, "Wave gradient did not change the rendered style");
        command["random_palette"] = true;
        engine.worldCommand(command);
        engine.render(5.1);
        const auto randomColors = capture(engine);
        waveAlpha(randomColors);
        require(different(tinted, randomColors) > 100 &&
                    randomColors.save(output.filePath(QString("wave-%1-random.png").arg(style))),
                "Random palette did not recolor the wave");
        require(tinted.save(output.filePath(QString("wave-%1-gradient.png").arg(style))), "Cannot save wave style");
        styles.append(engine.frameInformation().value("audioWaves").toObject());
    }
    command["flow_gradient"] = false;
    command["style"] = "tunnel";
    command["light"] = true;
    engine.worldCommand(command);
    engine.render(5.2);
    const auto light = capture(engine);
    require(light.save(output.filePath("wave-light.png")) && different(light, strong) > 500,
            "Wave light palette did not change");
    command["light"] = false;
    engine.worldCommand(command);
    engine.render(5.3);
    const auto beforeCamera = capture(engine);
    command["camera_motion"] = true;
    command["camera_path"] = "orbit";
    engine.worldCommand(command);
    const auto base = engine.frameInformation().value("audioWaves").toObject();
    for (int i = 1; i <= 360; ++i)
        engine.render(5.3 + i / 30.);
    const auto moved = engine.frameInformation().value("audioWaves").toObject();
    require(std::abs(base.value("cameraYaw").toDouble() - moved.value("cameraYaw").toDouble()) > .1 &&
                std::abs(base.value("cameraPitch").toDouble() - moved.value("cameraPitch").toDouble()) > .05 &&
                std::abs(base.value("cameraDistance").toDouble() - moved.value("cameraDistance").toDouble()) > .1,
            "Wave camera did not pan, rise and dolly");
    require(moved.value("bass").toDouble() < .005 && moved.value("beatPulse").toDouble() < .001 &&
                moved.value("waveExpansion").toDouble() < .005,
            "Wave retained source-loss energy");
    QJsonArray sizes;
    for (const QSize size : {QSize{288, 180}, QSize{320, 200}, QSize{352, 220}, QSize{480, 300}, QSize{320, 400},
                             QSize{480, 600}, QSize{160, 100}, QSize{160, 200}, QSize{160, 400}, QSize{240, 200},
                             QSize{320, 100}, QSize{320, 300}, QSize{480, 200}, QSize{480, 400}, QSize{480, 300},
                             QSize{640, 200}, QSize{640, 400}, QSize{800, 400}, QSize{960, 400}}) {
        Engine resized(unsigned(size.width()), unsigned(size.height()), hardware.AdapterLuid.LowPart,
                       hardware.AdapterLuid.HighPart, 192ull << 20, "builtin:audio-waves", output.filePath("cache"),
                       options);
        command["bands"] = silence;
        command["camera_motion"] = false;
        const int cells = std::clamp(size.width() / 80 * (size.height() / 100), 8, 48);
        command["footprint_cells"] = cells;
        resized.worldCommand(command);
        resized.render(0);
        const auto image = capture(resized);
        waveAlpha(image);
        // Footprint bounds already inset the host by 6 logical px; internal fitting must not clip.
        for (int x = 0; x < image.width(); ++x)
            require(qAlpha(image.pixel(x, 0)) == 0 && qAlpha(image.pixel(x, image.height() - 1)) == 0,
                    "Wave clipped vertical edge");
        for (int y = 0; y < image.height(); ++y)
            require(qAlpha(image.pixel(0, y)) == 0 && qAlpha(image.pixel(image.width() - 1, y)) == 0,
                    "Wave clipped horizontal edge");
        require(image.save(output.filePath(QString("wave-%1x%2.png").arg(size.width()).arg(size.height()))),
                "Cannot save actual size wave");
        const auto wave = resized.frameInformation().value("audioWaves").toObject();
        const double countScale = std::sqrt(cells / 8.);
        const int particles = wave.value("particles").toInt();
        const double pointSize = wave.value("pointSize").toDouble();
        require(std::abs(particles - 8192 * countScale) <= 32 && std::abs(pointSize - std::sqrt(countScale)) < .001,
                "Particle coverage did not scale with the logical footprint");
        if (size == QSize{320, 200} || cells >= 40) {
            auto activeCommand = command;
            activeCommand["flow_gradient"] = true;
            activeCommand["random_palette"] = true;
            for (int tick = 1; tick <= 150; ++tick) {
                QJsonArray bands;
                for (int band = 0; band < 63; ++band) {
                    bands.append(.018 + .014 * std::sin(.11 * tick + .35 * band) +
                                 (tick % 19 < 3 && band < 15 ? .09 : 0.));
                }
                activeCommand["bands"] = bands;
                resized.worldCommand(activeCommand);
                resized.render(tick / 30.);
            }
            const auto active = capture(resized);
            waveAlpha(active);
            require(different(image, active) > 500 &&
                        active.save(output.filePath(QString("wave-%1-cells-active.png").arg(cells))),
                    "Active large-layout wave did not render");
        }
        sizes.append(QJsonObject{{"width", size.width()},
                                 {"height", size.height()},
                                 {"safe", true},
                                 {"footprintCells", cells},
                                 {"particles", particles},
                                 {"pointSize", pointSize}});
    }
    command.remove("footprint_cells");
    command["camera_motion"] = false;
    command["bands"] = silence;
    engine.worldCommand(command);
    engine.render(17.4);
    require(!engine.needsFrame(), "Silent fixed wave retained an animation timer");
    const int beforeWake = engine.frameInformation().value("audioWaves").toObject().value("beatCount").toInt();
    QJsonArray wake;
    for (int i = 0; i < 63; ++i) {
        const double hz = 20 * std::pow(800., (i + .5) / 63);
        wake.append(hz >= 50 && hz <= 160 ? .075 : 0);
    }
    command["bands"] = wake;
    engine.worldCommand(command);
    engine.render(45);
    require(engine.frameInformation().value("audioWaves").toObject().value("beatCount").toInt() == beforeWake + 1,
            "First bass onset after a long idle was discarded as stale");
    double extremeTime = 46;
    QJsonArray full;
    for (int i = 0; i < 63; ++i)
        full.append(.8);
    command["bands"] = full;
    command["density"] = 1.5;
    command["amplitude"] = 2;
    command["point_size"] = 2.5;
    command["glow"] = 2;
    for (const auto* style : {"tunnel", "halo", "vortex"}) {
        command["style"] = style;
        for (int frame = 0; frame < 60; ++frame) {
            engine.worldCommand(command);
            engine.render(extremeTime);
            extremeTime += 1. / 30;
        }
        waveAlpha(capture(engine));
    }
    // Drive two identical creatures on the same clock. Only one receives the kick train.
    {
        Engine quietCreature(640, 400, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                             "builtin:space-creature", output.filePath("cache"), options);
        Engine liveCreature(640, 400, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                            "builtin:space-creature", output.filePath("cache"), options);
        QJsonObject input{{"type", "space-creature"}, {"bands", silence}};
        quietCreature.worldCommand(input);
        for (int frame = 0; frame <= 90; ++frame) {
            input["bands"] = frame % 15 < 5 ? full : silence;
            liveCreature.worldCommand(input);
            quietCreature.render(frame / 30.);
            liveCreature.render(frame / 30.);
        }
        const auto liveState = liveCreature.frameInformation().value("spaceCreature").toObject();
        const auto quietState = quietCreature.frameInformation().value("spaceCreature").toObject();
        require(liveState.value("cameraEye") == quietState.value("cameraEye") &&
                    liveState.value("cameraTarget") == quietState.value("cameraTarget"),
                "Music displaced the creature camera");
        const auto liveImage = capture(liveCreature);
        require(different(liveImage, capture(quietCreature)) > 500 &&
                    liveImage.save(output.filePath("space-creature-active.png")),
                "Audio did not modulate the creature membranes");
    }
    bool rejected = false;
    try {
        auto bad = command;
        bad["density"] = 100;
        engine.worldCommand(bad);
    } catch (const std::exception&) {
        rejected = true;
    }
    require(rejected, "Wave accepted unbounded density");
    options["paused"] = true;
    engine.configure(options);
    require(!engine.needsFrame(), "Paused wave requested animation");
    return {{"music", lively}, {"maximum_pulse", maximumPulse}, {"styles", styles},           {"camera_after", moved},
            {"sizes", sizes},  {"source_loss_cleared", true},   {"malformed_rejected", true}, {"paused_idle", true}};
}

QJsonObject creatureRhythmTests(const QDir& output, bool record) {
    const auto gpu = adapter();
    constexpr int size = 384;
    Engine scene(size, size, gpu.AdapterLuid.LowPart, gpu.AdapterLuid.HighPart, 192ull << 20, "builtin:space-creature",
                 output.filePath("cache"), {{"animate", true}, {"fps", 30}, {"diagnostics", true}});
    QImage previous, older;
    double flicker = 0, whitePixels = 0;
    int samples = 0;
    QJsonArray beats;
    int beatCount = 0;
    double crest = 0, glide = 0;
    QFile movie(output.filePath("creature.bgra"));
    if (record) {
        require(movie.open(QIODevice::WriteOnly | QIODevice::Truncate), "Cannot record creature frames");
    }
    for (int frame = 0; frame < 180; ++frame) {
        QJsonArray bands;
        // First two seconds hold a bass note; then four seconds of 120 BPM kicks.
        for (int band = 0; band < 63; ++band) {
            const bool bass = band >= 8 && band <= 18;
            bands.append(bass ? (frame < 60 || frame % 15 < 3 ? .16 : .002)
                              : .024 + .02 * std::sin(band * .65 + frame * 1.9));
        }
        scene.worldCommand({{"type", "space-creature"}, {"camera_motion", false}, {"bands", bands}});
        scene.render(frame / 30.);
        const auto state = scene.frameInformation().value("spaceCreature").toObject();
        if (state.value("beatCount").toInt() != beatCount) {
            beats.append(frame);
            beatCount = state.value("beatCount").toInt();
        }
        const double stroke = state.value("swimStroke").toDouble();
        if (frame >= 75 && frame % 15 == 3) {
            crest += stroke;
        } else if (frame >= 75 && frame % 15 == 14) {
            glide += stroke;
        }
        if (frame == 59) {
            require(stroke < .01, "Sustained bass retriggered the swim stroke");
        }
        const auto image = capture(scene);
        if (record && frame >= 60) {
            require(movie.write(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes()) ==
                        image.sizeInBytes(),
                    "Incomplete creature frame");
        }
        if (frame >= 30) {
            for (int y = 0; y < size; ++y) {
                const auto* now = reinterpret_cast<const QRgb*>(image.constScanLine(y));
                const auto* last = reinterpret_cast<const QRgb*>(previous.constScanLine(y));
                const auto* first = reinterpret_cast<const QRgb*>(older.constScanLine(y));
                for (int x = 0; x < size; ++x) {
                    const int luma = qGray(now[x]);
                    flicker += std::abs(luma - 2 * qGray(last[x]) + qGray(first[x]));
                    whitePixels += luma >= 235;
                }
            }
            ++samples;
        }
        older = previous;
        previous = image;
    }
    require(beats.size() == 8, "Unexpected kick count during steady bass and 120 BPM sequence");
    require(crest > 2 * glide && crest > 2.1, "Kick strokes did not separate from their recovery");
    const double pixels = double(samples) * size * size;
    return {{"beatFrames", beats},
            {"meanPeakStroke", crest / 7},
            {"meanRecoveryStroke", glide / 7},
            {"meanLumaSecondDifference", flicker / pixels},
            {"brightPixelFraction", whitePixels / pixels}};
}

QJsonObject audioWaveCameraTests(const QDir& output) {
    const auto hardware = adapter();
    const QJsonObject options{{"animate", true}, {"speed", 1},      {"fps", 30},          {"yaw", .65},
                              {"pitch", .18},    {"distance", 3.7}, {"diagnostics", true}};
    constexpr std::array<const char*, 3> fields{"cameraYaw", "cameraPitch", "cameraDistance"};
    QJsonArray paths;
    for (const auto* path : {"side", "orbit"}) {
        Engine scene(480, 300, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                     "builtin:audio-waves", output.filePath("cache"), options);
        Engine quiet(480, 300, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                     "builtin:audio-waves", output.filePath("cache"), options);
        QJsonObject command{
            {"type", "audio-waves"}, {"camera_motion", true}, {"camera_path", path}, {"camera_flythrough", false}};
        auto silentCommand = command;
        QJsonArray silence;
        for (int band = 0; band < 63; ++band) {
            silence.append(0.);
        }
        silentCommand["bands"] = silence;
        quiet.worldCommand(silentCommand);
        std::array<double, 3> minimum{1000, 1000, 1000}, maximum{-1000, -1000, -1000};
        QJsonArray shots;
        for (int frame = 0; frame <= 360; ++frame) {
            QJsonArray bands;
            for (int band = 0; band < 63; ++band) {
                bands.append(frame % 30 < 3 ? .8 : .035 + .015 * std::sin(frame * .1 + band * .45));
            }
            command["bands"] = bands;
            scene.worldCommand(command);
            scene.render(frame / 30.);
            const auto camera = scene.frameInformation().value("audioWaves").toObject();
            quiet.render(frame / 30.);
            const auto reference = quiet.frameInformation().value("audioWaves").toObject();
            for (const auto* field : {"cameraEye", "cameraTarget", "fittedDistance", "tunnelLength"}) {
                require(camera.value(field) == reference.value(field), "Music moved the wave camera");
            }
            for (size_t axis = 0; axis < fields.size(); ++axis) {
                const auto value = camera.value(fields[axis]).toDouble();
                minimum[axis] = std::min(minimum[axis], value);
                maximum[axis] = std::max(maximum[axis], value);
            }
            if (frame % 120 == 0) {
                const auto image = capture(scene);
                waveAlpha(image);
                const auto name = QString("camera-%1-%2.png").arg(path).arg(frame / 30);
                require(image.save(output.filePath(name)), "Cannot save automatic camera preview");
                shots.append(QJsonObject{{"seconds", frame / 30}, {"camera", camera}, {"file", name}});
            }
        }
        require(maximum[0] - minimum[0] > .25 && maximum[1] - minimum[1] > .12 && maximum[2] - minimum[2] > .08,
                "Automatic wave camera no longer has visible pan, rise and dolly");
        scene.input({{"kind", 1}, {"buttons", 1}, {"x", .5}, {"y", .5}});
        scene.input({{"kind", 0}, {"buttons", 1}, {"x", .56}, {"y", .54}});
        scene.input({{"kind", 2}, {"buttons", 0}, {"x", .56}, {"y", .54}});
        scene.render(12 + 1 / 30.);
        const auto manual = scene.frameInformation().value("audioWaves").toObject();
        for (int frame = 2; frame < 120; ++frame) {
            scene.render(12 + frame / 30.);
        }
        const auto held = scene.frameInformation().value("audioWaves").toObject();
        for (const auto* field : fields) {
            require(std::abs(manual.value(field).toDouble() - held.value(field).toDouble()) < .00001,
                    "Automatic camera fought manual framing during its hold interval");
        }
        for (int frame = 120; frame <= 180; ++frame) {
            scene.render(12 + frame / 30.);
        }
        const auto resumed = scene.frameInformation().value("audioWaves").toObject();
        require(std::abs(resumed.value("cameraYaw").toDouble() - held.value("cameraYaw").toDouble()) > .04,
                "Automatic wave camera did not resume after manual interaction");
        command["camera_motion"] = false;
        scene.worldCommand(command);
        scene.render(18 + 1 / 30.);
        const auto fixed = scene.frameInformation().value("audioWaves").toObject();
        for (int frame = 2; frame <= 30; ++frame) {
            scene.render(18 + frame / 30.);
        }
        const auto stopped = scene.frameInformation().value("audioWaves").toObject();
        for (const auto* field : fields) {
            require(fixed.value(field) == stopped.value(field), "Disabled automatic camera continued to move");
        }
        paths.append(QJsonObject{{"path", path},
                                 {"yaw_range", maximum[0] - minimum[0]},
                                 {"pitch_range", maximum[1] - minimum[1]},
                                 {"distance_range", maximum[2] - minimum[2]},
                                 {"manual_resume", true},
                                 {"fixed_mode", true},
                                 {"shots", shots}});
    }
    return {{"paths", paths}};
}

QJsonObject audioWaveFramingTests(const QDir& output) {
    const auto hardware = adapter();
    const QJsonObject options{{"animate", true}, {"speed", 1},      {"fps", 30},          {"yaw", .65},
                              {"pitch", .18},    {"distance", 3.7}, {"diagnostics", true}};
    QJsonArray layouts;
    for (const QSize size : {QSize{480, 600}, QSize{960, 300}, QSize{960, 600}}) {
        Engine scene(unsigned(size.width()), unsigned(size.height()), hardware.AdapterLuid.LowPart,
                     hardware.AdapterLuid.HighPart, 192ull << 20, "builtin:audio-waves", output.filePath("cache"),
                     options);
        QJsonObject command{
            {"type", "audio-waves"}, {"camera_motion", true}, {"camera_path", "side"}, {"camera_flythrough", false}};
        QJsonArray shots;
        qint64 submissionNs = 0;
        for (int frame = 0; frame <= 360; ++frame) {
            QJsonArray bands;
            for (int band = 0; band < 63; ++band) {
                bands.append(.035 + .015 * std::sin(frame * .1 + band * .45));
            }
            command["bands"] = bands;
            scene.worldCommand(command);
            QElapsedTimer timer;
            timer.start();
            scene.render(frame / 30.);
            submissionNs += timer.nsecsElapsed();
            if (frame >= 240 && frame % 60 == 0) {
                const auto image = capture(scene);
                QRect ink;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        if (qAlpha(image.pixel(x, y)) >= 48) {
                            ink = ink.united(QRect(x, y, 1, 1));
                        }
                    }
                }
                const auto name = QString("framing-%1x%2-%3.png").arg(size.width()).arg(size.height()).arg(frame / 30);
                require(image.save(output.filePath(name)), "Cannot save wave framing preview");
                std::fprintf(stderr, "%dx%d t=%d fill=%.3fx%.3f effect=%s\n", size.width(), size.height(), frame / 30,
                             double(ink.width()) / size.width(), double(ink.height()) / size.height(),
                             QJsonDocument(scene.frameInformation().value("audioWaves").toObject())
                                 .toJson(QJsonDocument::Compact)
                                 .constData());
                shots.append(QJsonObject{{"seconds", frame / 30},
                                         {"width_fill", double(ink.width()) / size.width()},
                                         {"height_fill", double(ink.height()) / size.height()},
                                         {"file", name},
                                         {"effect", scene.frameInformation().value("audioWaves")}});
                require(ink.width() > size.width() * .7 && ink.height() > size.height() * .7,
                        "Wave luminous body leaves excessive unused width or height");
            }
        }
        layouts.append(QJsonObject{{"width", size.width()},
                                   {"height", size.height()},
                                   {"shots", shots},
                                   {"cpu_submission_mean_ms", double(submissionNs) / 361000000.}});
    }
    Engine pulse(320, 200, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                 "builtin:audio-waves", output.filePath("cache"), options);
    QJsonArray burst, silence;
    for (int band = 0; band < 63; ++band) {
        burst.append(.08);
        silence.append(0);
    }
    QJsonObject command{{"type", "audio-waves"}, {"camera_motion", false}, {"retention_seconds", 5}, {"bands", burst}};
    for (int frame = 0; frame < 12; ++frame) {
        pulse.worldCommand(command);
        pulse.render(frame / 30.);
    }
    command["bands"] = silence;
    double retained = 0;
    for (int frame = 12; frame <= 210; ++frame) {
        pulse.worldCommand(command);
        pulse.render(frame / 30.);
        if (frame == 105) {
            retained = pulse.frameInformation().value("audioWaves").toObject().value("retainedActivity").toDouble();
        }
    }
    require(retained > .02, "Wave rings disappear before their configured retention interval");
    require(!pulse.needsFrame(), "Expired silent rings keep the fixed camera scene awake");
    return {{"layouts", layouts}, {"retained_activity_at_3_5s", retained}, {"expired_idle", true}};
}

QJsonObject audioWaveFlightTests(const QDir& output) {
    const auto hardware = adapter();
    const QJsonObject options{{"animate", true}, {"speed", 1}, {"fps", 30}, {"diagnostics", true}};
    QJsonArray styles;
    for (const auto* style : {"tunnel", "halo", "vortex"}) {
        Engine scene(480, 300, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                     "builtin:audio-waves", output.filePath("cache"), options);
        QJsonObject command{
            {"type", "audio-waves"}, {"style", style}, {"camera_motion", true}, {"camera_flythrough", true}};
        QJsonArray shots;
        const bool tunnel = QString::fromLatin1(style) == "tunnel";
        const int frames = tunnel ? 2580 : 900;
        int insideFrames = 0, visits = 0, headFrames = 0, wideFrames = 0;
        bool wasInside = false;
        double nearest = 1000, firstAxis = 1000, lastAxis = -1000;
        double firstNormalized = 1000, lastNormalized = -1000;
        for (int frame = 0; frame <= frames; ++frame) {
            QJsonArray bands;
            for (int band = 0; band < 63; ++band) {
                bands.append(.025 + .02 * std::sin(frame * .07 + band * .4));
            }
            command["bands"] = bands;
            scene.worldCommand(command);
            scene.render(frame / 30.);
            const auto camera = scene.frameInformation().value("audioWaves").toObject();
            const auto eye = camera.value("cameraEye").toArray();
            const double distance = camera.value("cameraViewDistance").toDouble();
            require(std::isfinite(distance) && distance > .03, "Flythrough camera has a degenerate viewing direction");
            nearest = std::min(nearest, distance);
            const bool inside = camera.value("cameraInside").toBool();
            visits += inside && !wasInside;
            wasInside = inside;
            if (tunnel && camera.value("cameraVisitBlend").toDouble() < .01) {
                const double focus = camera.value("cameraHeadBlend").toDouble();
                if (focus > .95) {
                    const auto target = camera.value("cameraTarget").toArray();
                    require(target[0].toDouble() / camera.value("tunnelLength").toDouble() < -.32,
                            "Head shot lost the emitter");
                    ++headFrames;
                }
                wideFrames += focus < .05;
            }
            if (inside) {
                ++insideFrames;
                const int axis = QString::fromLatin1(style) == "tunnel" ? 0
                                 : QString::fromLatin1(style) == "halo" ? 2
                                                                        : 1;
                firstAxis = std::min(firstAxis, eye[axis].toDouble());
                lastAxis = std::max(lastAxis, eye[axis].toDouble());
                const double extent = axis == 0 ? camera.value("tunnelLength").toDouble() : axis == 2 ? 4.4 : 4.8;
                const double normalized = eye[axis].toDouble() / extent;
                firstNormalized = std::min(firstNormalized, normalized);
                lastNormalized = std::max(lastNormalized, normalized);
            }
            if (frame % 180 == 0 || (tunnel && frame == 80 * 30)) {
                const auto image = capture(scene);
                int visible = 0;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        const auto pixel = image.pixel(x, y);
                        require(std::max({qRed(pixel), qGreen(pixel), qBlue(pixel)}) <= qAlpha(pixel),
                                "Near-plane crossing broke premultiplied transparency");
                        visible += qAlpha(pixel) > 8;
                    }
                }
                const auto file = QString("flight-%1-%2.png").arg(style).arg(frame / 30);
                require(image.save(output.filePath(file)), "Cannot save internal camera preview");
                if (visible <= 50) {
                    std::fprintf(stderr, "%s t=%d visible=%d effect=%s\n", style, frame / 30, visible,
                                 QJsonDocument(camera).toJson(QJsonDocument::Compact).constData());
                }
                require(visible > 50, "Flythrough camera lost the entire scene");
                shots.append(QJsonObject{{"seconds", frame / 30}, {"effect", camera}, {"file", file}});
            }
        }
        if (tunnel) {
            require(visits == 1 && insideFrames > frames * .015 && insideFrames < frames * .07 &&
                        headFrames > frames * .20 && wideFrames > frames * .25,
                    "Tunnel tour must favor emitter and exterior views with one short flythrough");
        }
        require((tunnel || insideFrames > 120) && firstNormalized < 0 && lastNormalized > 0 &&
                    lastNormalized - firstNormalized > .5 && nearest < 1,
                "Camera did not enter and traverse the ring field");
        styles.append(QJsonObject{{"style", style},
                                  {"frames", frames + 1},
                                  {"visits", visits},
                                  {"head_frames", headFrames},
                                  {"wide_frames", wideFrames},
                                  {"inside_frames", insideFrames},
                                  {"axis_travel", lastAxis - firstAxis},
                                  {"normalized_axis_travel", lastNormalized - firstNormalized},
                                  {"nearest_view_distance", nearest},
                                  {"shots", shots}});
    }
    return {{"styles", styles}};
}

QJsonObject audioWaveBenchmark(QSize size, const QString& style) {
    const bool creature = style == "space-creature";
    const QString asset = creature ? "builtin:space-creature" : "builtin:audio-waves";
    HostDevice gpu;
    QJsonArray runs;
    for (int fps : {30, 60}) {
        cd::scene3d::Session scene;
        QJsonObject options{{"fps", fps}, {"animate", true}, {"diagnostics", true},
                            {"yaw", .65}, {"pitch", .18},    {"distance", 3.7}};
        scene.configure(asset, options);
        const auto tick = [&] {
            scene.texture(gpu.device.Get(), gpu.context.Get(), size);
        };
        until(
            [&] {
                return counter(scene.snapshot(), "frames") > 0 || scene.state() == 3;
            },
            tick, 25000, "Wave load timed out");
        require(scene.state() == 2, "Wave worker failed");
        QElapsedTimer clock;
        clock.start();
        const auto initial = counter(scene.snapshot(), "frames");
        uint64_t observed = initial, queries = 0, sequence = 0;
        qint64 lastAudio = -100;
        std::vector<double> cpu, gpuTime;
        until(
            [&] {
                return clock.elapsed() >= 3500;
            },
            [&] {
                tick();
                if (clock.elapsed() - lastAudio >= 33) {
                    QJsonArray bands;
                    for (int i = 0; i < 63; ++i)
                        bands.append(.04 + .03 * std::sin(clock.elapsed() * .01 + i * .3));
                    QJsonObject packet{{"type", creature ? "space-creature" : "audio-waves"}, {"bands", bands}};
                    if (!creature) {
                        packet["style"] = style;
                    }
                    scene.worldCommand(packet, ++sequence);
                    lastAudio = clock.elapsed();
                }
                const auto data = scene.snapshot();
                if (counter(data, "frames") != observed) {
                    observed = counter(data, "frames");
                    if (data.value("cpuMs").toDouble(-1) >= 0)
                        cpu.push_back(data.value("cpuMs").toDouble());
                    if (counter(data, "gpuSamples") > queries && data.value("gpuMs").toDouble(-1) >= 0) {
                        queries = counter(data, "gpuSamples");
                        gpuTime.push_back(data.value("gpuMs").toDouble());
                    }
                }
            },
            5000, "Wave benchmark timed out");
        const double actual = (counter(scene.snapshot(), "frames") - initial) * 1000. / clock.elapsed();
        const auto median = [](std::vector<double> v) {
            std::sort(v.begin(), v.end());
            return v.empty() ? -1. : v[v.size() / 2];
        };
        require(actual > fps * .85 && actual < fps * 1.15 && !gpuTime.empty(),
                "Wave cadence or GPU timings unavailable");
        require(scene.snapshot().value(creature ? "spaceCreature" : "audioWaves").toObject().value("bass").toDouble() >
                        .01 &&
                    !scene.snapshot().contains("worldCommandError"),
                "Wave spectrum did not reach worker");
        runs.append(QJsonObject{{"width", size.width()},
                                {"height", size.height()},
                                {"requested_fps", fps},
                                {"actual_fps", actual},
                                {"cpu_submit_median_ms", median(cpu)},
                                {"gpu_timestamp_median_ms", median(gpuTime)},
                                {"status", scene.snapshot()}});
        options["paused"] = true;
        scene.configure(asset, options);
        pump(200);
        tick();
        pump(200);
        tick();
        const auto stopped = counter(scene.snapshot(), "frames");
        pump(500);
        tick();
        require(counter(scene.snapshot(), "frames") == stopped, "Paused wave kept rendering");
        scene.stop();
        pump(200);
    }
    return {{"runs", runs},
            {"note", "Bounded GPU command timestamps, not utilization; CPU submission reported separately."}};
}

QJsonObject audioWaveReference(const QDir& output, const QString& path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly) && input.size() < 4 * 1024 * 1024,
            "Reference spectrum unavailable or too large");
    const auto data = QJsonDocument::fromJson(input.readAll()).object();
    const auto frames = data.value("frames").toArray();
    require(!frames.isEmpty() && frames.size() <= 1800, "Reference spectrum frame budget invalid");
    const auto hardware = adapter();
    QJsonObject options{{"animate", true}, {"speed", 1},      {"fps", 30},          {"yaw", .9},
                        {"pitch", .16},    {"distance", 3.7}, {"diagnostics", true}};
    const auto sizeArgument = QCoreApplication::arguments().value(4);
    const int split = sizeArgument.indexOf('x');
    const unsigned width = split > 0 ? sizeArgument.left(split).toUInt() : 960;
    const unsigned height = split > 0 ? sizeArgument.mid(split + 1).toUInt() : 600;
    require(width > 0 && width <= 2048 && height > 0 && height <= 2048, "Invalid reference output dimensions");
    Engine engine(width, height, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                  "builtin:audio-waves", output.filePath("cache"), options);
    const bool light = QCoreApplication::arguments().value(5) == "light";
    const bool tour = QCoreApplication::arguments().contains("--camera-tour");
    const int frameCount = tour ? 2580 : int(frames.size());
    QJsonObject command{{"type", "audio-waves"}, {"camera_motion", true}, {"pixel_scale", 1.5}, {"light", light}};
    QJsonArray captures;
    for (int i = 0; i < frameCount; ++i) {
        command["bands"] = frames[i % frames.size()];
        engine.worldCommand(command);
        engine.render(i / 30.);
        if (tour ? i % 6 == 0 : i >= 120 && i < 240 && i % 2 == 0) {
            const auto raw = capture(engine);
            if (i == 152) {
                require(raw.save(output.filePath("gallery.png")), "Cannot save transparent gallery frame");
            }
            QImage display(raw.size(), QImage::Format_RGB32);
            display.fill(light ? Qt::white : QColor(2, 4, 11));
            {
                QPainter painter(&display);
                painter.drawImage(0, 0, raw);
            }
            QDir().mkpath(output.filePath("motion-frames"));
            const auto name =
                QString("motion-frames/frame-%1.png").arg(tour ? i / 6 : (i - 120) / 2, 3, 10, QChar('0'));
            require(display.save(output.filePath(name)), "Cannot save bounded motion preview frame");
        }
        if (i % 120 == 119 || i == frameCount - 1) {
            const auto raw = capture(engine);
            waveAlpha(raw);
            QImage display(raw.size(), QImage::Format_RGB32);
            display.fill(light ? Qt::white : QColor(2, 4, 11));
            {
                QPainter painter(&display);
                painter.drawImage(0, 0, raw);
            }
            const auto name = QString("reference-%1.png").arg(i + 1);
            require(display.save(output.filePath(name)), "Cannot save reference-driven output");
            captures.append(QJsonObject{
                {"frame", i + 1}, {"file", name}, {"effect", engine.frameInformation().value("audioWaves")}});
        }
    }
    return {{"frames", frameCount},
            {"source_start_seconds", data.value("source_start_seconds")},
            {"captures", captures},
            {"note", "Actual reference audio FFT drives the procedural renderer; concept images are not used."}};
}

QJsonObject fountainMotion(const QDir& output) {
    const auto hardware = adapter();
    const QJsonObject options{{"animate", true}, {"speed", 1},      {"fps", 60},          {"yaw", .4},
                              {"pitch", .48},    {"distance", 3.7}, {"diagnostics", true}};
    Engine scene(480, 600, hardware.AdapterLuid.LowPart, hardware.AdapterLuid.HighPart, 192ull << 20,
                 "builtin:fountain", output.filePath("cache"), options);
    QJsonArray silence;
    for (unsigned i = 0; i < 63; ++i) {
        silence.append(0);
    }
    QJsonObject command{{"type", "fountain"}, {"bands", silence},     {"camera_mode", "fixed"},
                        {"pattern", "auto"},  {"choreography", true}, {"random_choreography", true}};
    scene.worldCommand(command);
    QDir().mkpath(output.filePath("motion-frames"));
    for (int frame = 0; frame < 360; ++frame) {
        scene.render(frame / 60.);
        if (frame >= 120 && frame % 4 == 0) {
            const auto raw = capture(scene);
            QImage display(raw.size(), QImage::Format_RGB32);
            display.fill(QColor(8, 13, 20));
            {
                QPainter painter(&display);
                painter.drawImage(0, 0, raw);
            }
            const auto name = QString("motion-frames/frame-%1.png").arg((frame - 120) / 4, 3, 10, QChar('0'));
            require(display.save(output.filePath(name)), "Cannot save fountain steering preview");
        }
    }
    return {{"frames", 60}, {"nozzle_steering", true}, {"camera_fixed", true}, {"effect", scene.frameInformation()}};
}

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    if (application.arguments().size() < 3) {
        return 2;
    }
    const auto mode = application.arguments()[1];
    const QDir output(application.arguments()[2]);
    QDir().mkpath(output.absolutePath());
    QJsonObject report{{"mode", mode}, {"passed", false}};
    int status = 0;
    try {
        require(mode == "engine" || mode == "session" || mode == "session-admission" || mode == "benchmark" ||
                    mode == "assets" || mode == "lifecycle" || mode == "endurance" || mode == "world" ||
                    mode == "world-session" || mode == "world-endurance" || mode == "world-faults" ||
                    mode == "fountain" || mode == "fountain-benchmark" || mode == "fountain-rhythm" ||
                    mode == "audio-waves" || mode == "audio-waves-benchmark" || mode == "audio-waves-reference" ||
                    mode == "audio-waves-camera" || mode == "audio-waves-framing" || mode == "fountain-motion" ||
                    mode == "audio-waves-flight" || mode == "creature-rhythm" || mode == "recovery",
                "Unknown Scene3D test mode");
        if (mode == "session-admission") {
            HostDevice gpu;
            report["admission"] = concurrentSessions(gpu, {{"animate", false}, {"fps", 30}});
        } else if (mode == "lifecycle" || mode == "endurance" || mode == "world-endurance") {
            const auto amount = application.arguments().value(3).toUInt();
            report["results"] = mode == "lifecycle"
                                    ? lifecycleTests(amount ? amount : 500)
                                    : runScene3DEndurance(output, amount ? amount : 7200, mode == "world-endurance");
        } else {
            report["results"] =
                mode == "recovery"          ? runScene3DRecoveryTests()
                : mode == "creature-rhythm" ? creatureRhythmTests(output, application.arguments().contains("--record"))
                : mode == "fountain-motion" ? fountainMotion(output)
                : mode == "audio-waves-reference" ? audioWaveReference(output, application.arguments().value(3))
                : mode == "audio-waves-flight"    ? audioWaveFlightTests(output)
                : mode == "audio-waves-framing"   ? audioWaveFramingTests(output)
                : mode == "audio-waves-camera"    ? audioWaveCameraTests(output)
                : mode == "audio-waves"           ? audioWaveTests(output)
                : mode == "audio-waves-benchmark"
                    ? audioWaveBenchmark(
                          application.arguments().value(3) == "large" ? QSize{960, 600} : QSize{480, 300},
                          application.arguments().value(4, "tunnel"))
                : mode == "fountain-rhythm"    ? fountainRhythmTests(output)
                : mode == "fountain-benchmark" ? benchmarkTests(true)
                : mode == "fountain"           ? fountainTests(output)
                : mode == "world-faults"       ? worldFailureTests(output)
                : mode == "world-session"      ? worldSessionTests()
                : mode == "world"              ? worldTests(output)
                : mode == "engine"             ? engineTests(output)
                : mode == "session"            ? sessionTests(output)
                : mode == "assets"             ? scene3dAssetTests(output)
                                               : benchmarkTests();
        }
        report["passed"] = true;
    } catch (const std::exception& error) {
        report["error"] = QString::fromUtf8(error.what());
        std::fprintf(stderr, "%s\n", error.what());
        status = 1;
    }
    QFile result(output.filePath(mode + ".json"));
    const auto bytes = QJsonDocument(report).toJson();
    if (!result.open(QIODevice::WriteOnly | QIODevice::Truncate) || result.write(bytes) != bytes.size()) {
        return 2;
    }
    return status;
}
