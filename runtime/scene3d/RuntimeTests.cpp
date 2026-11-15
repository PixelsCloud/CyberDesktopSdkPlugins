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
#include <QString>
#include <QVariant>
#include <algorithm>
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
    QJsonArray admissionResults;
    std::vector<std::unique_ptr<Session>> simultaneous;
    for (int i = 0; i < 5; ++i) {
        auto next = std::make_unique<Session>();
        next->configure("builtin:orbit", options);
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
    require(admitted == 4 && rejected == 1, "GPU / worker admission budget was not enforced");
    simultaneous.clear();
    pump(500);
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

QJsonObject benchmarkTests() {
    HostDevice gpu;
    QJsonArray runs;
    for (int fps : {30, 60}) {
        cd::scene3d::Session scene;
        scene.configure("builtin:orbit", {{"fps", fps},
                                          {"animate", true},
                                          {"shadows", true},
                                          {"ibl", true},
                                          {"diagnostics", true},
                                          {"instanceId", "benchmark-validation"}});
        until(
            [&] {
                return counter(scene.snapshot(), "frames") > 0 || scene.snapshot().value("state").toInt() == 3;
            },
            [&] {
                scene.texture(gpu.device.Get(), gpu.context.Get(), {512, 512});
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
        until(
            [&] {
                return clock.elapsed() >= 3500;
            },
            [&] {
                QElapsedTimer host;
                host.start();
                scene.texture(gpu.device.Get(), gpu.context.Get(), {512, 512});
                maximumHost = std::max(maximumHost, host.nsecsElapsed() / 1e6);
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
        runs.append(QJsonObject{{"requested_fps", fps},
                                {"frames", int(frames)},
                                {"actual_fps", frames * 1000. / clock.elapsed()},
                                {"cpu_submit_median_ms", median(cpu)},
                                {"gpu_timestamp_median_ms", median(gpuTimes)},
                                {"host_max_submit_ms", maximumHost},
                                {"status", scene.snapshot()}});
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
        require(mode == "engine" || mode == "session" || mode == "benchmark" || mode == "assets" ||
                    mode == "lifecycle" || mode == "endurance" || mode == "world" || mode == "world-session" ||
                    mode == "world-endurance" || mode == "world-faults",
                "Unknown Scene3D test mode");
        if (mode == "lifecycle" || mode == "endurance" || mode == "world-endurance") {
            const auto amount = application.arguments().value(3).toUInt();
            report["results"] = mode == "lifecycle"
                                    ? lifecycleTests(amount ? amount : 500)
                                    : runScene3DEndurance(output, amount ? amount : 7200, mode == "world-endurance");
        } else {
            report["results"] = mode == "world-faults"    ? worldFailureTests(output)
                                : mode == "world-session" ? worldSessionTests()
                                : mode == "world"         ? worldTests(output)
                                : mode == "engine"        ? engineTests(output)
                                : mode == "session"       ? sessionTests(output)
                                : mode == "assets"        ? scene3dAssetTests(output)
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
