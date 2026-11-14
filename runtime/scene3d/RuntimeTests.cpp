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
        broken.configure("builtin:orbit", options);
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
        scene.configure(index % 3 == 0   ? "builtin:skin"
                        : index % 3 == 1 ? "builtin:morph"
                                         : "builtin:orbit",
                        {{"fps", 30},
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
                    mode == "lifecycle" || mode == "endurance",
                "Unknown Scene3D test mode");
        if (mode == "lifecycle" || mode == "endurance") {
            const auto amount = application.arguments().value(3).toUInt();
            report["results"] = mode == "lifecycle" ? lifecycleTests(amount ? amount : 500)
                                                    : runScene3DEndurance(output, amount ? amount : 7200);
        } else {
            report["results"] = mode == "engine"    ? engineTests(output)
                                : mode == "session" ? sessionTests(output)
                                : mode == "assets"  ? scene3dAssetTests(output)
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
