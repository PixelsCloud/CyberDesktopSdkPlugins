#include "runtime/scene3d/Endurance.h"

#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSize>
#include <QThread>
#include <QVariant>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "runtime/scene3d/Session.h"

namespace {
using Microsoft::WRL::ComPtr;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

void require(bool value, const std::string& message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

uint64_t integer(const QJsonObject& data, const char* key) {
    return data.value(key).toVariant().toULongLong();
}

struct ProcessSample {
    uint64_t cpu = 0, privateBytes = 0, workingSet = 0;
    DWORD handles = 0;
};

uint64_t ticks(const FILETIME& time) {
    return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

ProcessSample processSample(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    PROCESS_MEMORY_COUNTERS_EX memory{};
    ProcessSample result;
    require(GetProcessTimes(process, &created, &exited, &kernel, &user) &&
                GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)) &&
                GetProcessHandleCount(process, &result.handles),
            "Cannot sample an owned endurance process");
    result.cpu = ticks(kernel) + ticks(user);
    result.privateBytes = memory.PrivateUsage;
    result.workingSet = memory.WorkingSetSize;
    return result;
}

QJsonObject processJson(const ProcessSample& value, const ProcessSample& previous, double elapsedSeconds) {
    const double cpu = elapsedSeconds > 0 ? double(value.cpu - previous.cpu) / (elapsedSeconds * 100000.) : 0;
    return {{"privateBytes", QString::number(value.privateBytes)},
            {"workingSet", QString::number(value.workingSet)},
            {"handles", int(value.handles)},
            {"cpuOneCorePercent", cpu},
            {"cpuMachinePercent", cpu / GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)}};
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) {
        return -1;
    }
    std::sort(values.begin(), values.end());
    return values[std::min(values.size() - 1, size_t(fraction * double(values.size() - 1)))];
}

void atomicJson(const QString& path, const QJsonObject& object) {
    QSaveFile file(path);
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(),
            "Cannot publish endurance progress");
}

void events() {
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QThread::msleep(2);
}
}  // namespace

QJsonObject runScene3DEndurance(const QDir& output, unsigned seconds, bool sharedWorlds) {
    require(seconds >= 60 && seconds <= 14400, "Endurance duration must be 60..14400 seconds");
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level;
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0};
    require(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        levels, 1, D3D11_SDK_VERSION, &device, &level, &context)),
            "Endurance host GPU is unavailable");
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter3> memoryAdapter;
    require(
        SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&memoryAdapter)),
        "Endurance DXGI memory-budget interface is unavailable");
    constexpr size_t count = 4;
    std::array<std::unique_ptr<cd::scene3d::Session>, count> scenes;
    std::array<Handle, count> workers{Handle(nullptr, &CloseHandle), Handle(nullptr, &CloseHandle),
                                      Handle(nullptr, &CloseHandle), Handle(nullptr, &CloseHandle)};
    const std::array<const char*, count> assets =
        sharedWorlds
            ? std::array<const char*, count>{"builtin:shared", "builtin:physics", "builtin:skin", "builtin:morph"}
            : std::array<const char*, count>{"builtin:orbit", "builtin:skin", "builtin:morph", "builtin:orbit"};
    for (size_t i = 0; i < count; ++i) {
        scenes[i] = std::make_unique<cd::scene3d::Session>();
        scenes[i]->configure(assets[i], {{"fps", 30},
                                         {"animate", true},
                                         {"interactive", true},
                                         {"ibl", true},
                                         {"shadows", true},
                                         {"diagnostics", true}});
    }
    QElapsedTimer loading;
    loading.start();
    for (;;) {
        bool ready = true;
        for (const auto& scene : scenes) {
            scene->texture(device.Get(), context.Get(), {512, 512});
            require(scene->state() != 3, scene->snapshot().value("message").toString().toStdString());
            ready &= integer(scene->snapshot(), "frames") > 0;
        }
        context->Flush();
        if (ready) {
            break;
        }
        require(loading.elapsed() < 25000, "Endurance scenes did not become ready");
        events();
    }
    std::array<ProcessSample, count + 1> previous{}, baseline{}, latest{};
    std::array<std::vector<double>, count> gpuTimes, submitTimes;
    std::array<uint64_t, count> seenGpu{}, seenFrames{}, firstFrames{}, pids{};
    for (size_t i = 0; i < count; ++i) {
        const auto data = scenes[i]->snapshot();
        pids[i] = integer(data, "pid");
        workers[i].reset(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, DWORD(pids[i])));
        require(bool(workers[i]), "Cannot observe an owned endurance worker");
        previous[i + 1] = processSample(workers[i].get());
        firstFrames[i] = integer(data, "frames");
        gpuTimes[i].reserve(64);
        submitTimes[i].reserve(64);
    }
    previous[0] = processSample(GetCurrentProcess());
    baseline = previous;
    const auto prefix = sharedWorlds ? QString("world-endurance") : QString("endurance");
    QFile stream(output.filePath(prefix + "-samples.jsonl"));
    require(stream.open(QIODevice::WriteOnly | QIODevice::Truncate), "Cannot open endurance trend output");
    QElapsedTimer duration;
    duration.start();
    qint64 nextSample = 0, previousSample = 0;
    unsigned sampleCount = 0, inputCounter = 0, physicsCounter = 0;
    std::vector<double> hostTimes;
    hostTimes.reserve(8192);
    qint64 hostWindow = -1;
    unsigned windowSamples = 0;
    const auto progressPath = output.filePath(prefix + "-progress.json");
    while (duration.elapsed() < qint64(seconds) * 1000) {
        const auto now = duration.elapsed();
        if (now / 10000 != hostWindow) {
            hostWindow = now / 10000;
            windowSamples = 0;
        }
        // Eight real adoption batches per ten-second window, at most 8192.
        const bool measure = hostTimes.size() < 8192 && windowSamples < 8 && now > 2000 && now % 10000 < 1200;
        QElapsedTimer batch;
        if (measure) {
            batch.start();
        }
        bool changed = false;
        for (size_t i = 0; i < count; ++i) {
            bool adopted = false;
            scenes[i]->texture(device.Get(), context.Get(), {512, 512}, &adopted);
            changed |= adopted;
            require(scenes[i]->state() != 3, scenes[i]->snapshot().value("message").toString().toStdString());
            if (now < 6000) {
                const auto data = scenes[i]->snapshot();
                const auto frames = integer(data, "frames"), gpuSamples = integer(data, "gpuSamples");
                if (frames != seenFrames[i] && submitTimes[i].size() < 64 && data.value("cpuMs").toDouble(-1) >= 0) {
                    submitTimes[i].push_back(data.value("cpuMs").toDouble());
                }
                if (gpuSamples > seenGpu[i] && gpuTimes[i].size() < 64 && data.value("gpuMs").toDouble(-1) >= 0) {
                    gpuTimes[i].push_back(data.value("gpuMs").toDouble());
                }
                seenFrames[i] = frames;
                seenGpu[i] = gpuSamples;
            }
        }
        context->Flush();
        if (measure && changed) {
            ++windowSamples;
            hostTimes.push_back(batch.nsecsElapsed() / 1e6);
        }
        if (now >= nextSample) {
            latest[0] = processSample(GetCurrentProcess());
            QJsonArray workerData;
            uint64_t resourceBytes = 0;
            for (size_t i = 0; i < count; ++i) {
                latest[i + 1] = processSample(workers[i].get());
                const auto data = scenes[i]->snapshot();
                require(integer(data, "pid") == pids[i], "Endurance worker unexpectedly restarted");
                resourceBytes += integer(data, "gpuBytes") + integer(data, "hostGpuBytes");
                workerData.append(QJsonObject{
                    {"process", processJson(latest[i + 1], previous[i + 1], (now - previousSample) / 1000.)},
                    {"frames", data.value("frames")},
                    {"pid", double(pids[i])},
                    {"state", int(scenes[i]->state())}});
            }
            DXGI_QUERY_VIDEO_MEMORY_INFO memory{};
            require(SUCCEEDED(memoryAdapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory)),
                    "Endurance DXGI budget sampling failed");
            QJsonObject row{{"elapsed_ms", now},
                            {"host", processJson(latest[0], previous[0], (now - previousSample) / 1000.)},
                            {"workers", workerData},
                            {"descriptor_gpu_bytes", QString::number(resourceBytes)},
                            {"host_dxgi_usage", QString::number(memory.CurrentUsage)},
                            {"host_dxgi_budget", QString::number(memory.Budget)}};
            const auto line = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
            require(stream.write(line) == line.size() && stream.flush(), "Cannot write endurance trend sample");
            if (now >= 30000 && previousSample < 30000) {
                baseline = latest;
            }
            atomicJson(progressPath, {{"state", "running"},
                                      {"seconds", now / 1000.},
                                      {"target_seconds", int(seconds)},
                                      {"samples", int(++sampleCount)},
                                      {"latest", row}});
            if (now % 60000 < 10000) {
                std::printf("Endurance %.0f/%u seconds, %u resource samples\n", now / 1000., seconds, sampleCount);
                std::fflush(stdout);
            }
            previous = latest;
            previousSample = now;
            nextSample += 10000;
        }
        // Exercise camera state periodically without changing workload size or quality.
        if (now / 600000 > inputCounter) {
            ++inputCounter;
            for (const auto& scene : scenes) {
                const auto sequence = uint64_t(now) * 4 + 1;
                scene->input(
                    {{"kind", 1}, {"buttons", 1}, {"x", .5}, {"y", .5}, {"inputSequence", QString::number(sequence)}});
                scene->input({{"kind", 0},
                              {"buttons", 1},
                              {"x", .53},
                              {"y", .51},
                              {"inputSequence", QString::number(sequence + 1)}});
                scene->input({{"kind", 2}, {"x", .53}, {"y", .51}, {"inputSequence", QString::number(sequence + 2)}});
            }
        }
        if (sharedWorlds && now / 20000 > physicsCounter) {
            ++physicsCounter;
            // Keep the real solver active through repeated drops/collisions;
            // natural idle/sleep is separately qualified for sixty seconds.
            scenes[1]->worldCommand({{"type", "reset"}}, uint64_t(now) * 4 + 4);
        }
        events();
    }
    QJsonArray results;
    for (size_t i = 0; i < count + 1; ++i) {
        latest[i] = processSample(i == 0 ? GetCurrentProcess() : workers[i - 1].get());
        const auto growth = std::max<uint64_t>(16ull << 20, baseline[i].privateBytes / 20);
        require(latest[i].privateBytes <= baseline[i].privateBytes + growth,
                "Endurance process memory exceeded warmed growth budget");
        require(latest[i].handles <= baseline[i].handles + 8, "Endurance process handle growth exceeded budget");
        results.append(
            QJsonObject{{"baseline", processJson(baseline[i], baseline[i], 0)},
                        {"final", processJson(latest[i], previous[i], (duration.elapsed() - previousSample) / 1000.)}});
    }
    QJsonArray states, timings;
    for (size_t i = 0; i < count; ++i) {
        const auto data = scenes[i]->snapshot();
        const auto fps = double(integer(data, "frames") - firstFrames[i]) * 1000 / duration.elapsed();
        if (!sharedWorlds || i != 0) {
            require(fps >= 27, "Endurance scene failed the 30 FPS workload progress budget");
            require(!gpuTimes[i].empty(), "Endurance obtained no valid GPU timestamp samples");
        } else {
            require(integer(data, "frames") <= firstFrames[i] + uint64_t(inputCounter) * 3,
                    "Static shared scene rendered without an explicit input");
        }
        states.append(data);
        timings.append(QJsonObject{{"actual_fps", fps},
                                   {"initial_gpu_samples", int(gpuTimes[i].size())},
                                   {"initial_gpu_median_ms", percentile(gpuTimes[i], .5)},
                                   {"initial_gpu_p95_ms", percentile(gpuTimes[i], .95)},
                                   {"initial_cpu_submit_median_ms", percentile(submitTimes[i], .5)}});
        scenes[i]->stop();
    }
    QElapsedTimer drain;
    drain.start();
    while (drain.elapsed() < 500) {
        events();
    }
    const auto report =
        QJsonObject{{"seconds", int(seconds)},
                    {"shared_worlds", sharedWorlds},
                    {"instances", 4},
                    {"resource_sample_count", int(sampleCount)},
                    {"processes", results},
                    {"timings", timings},
                    {"status", states},
                    {"host_adoption_samples", int(hostTimes.size())},
                    {"host_adoption_p95_ms", percentile(hostTimes, .95)},
                    {"host_adoption_max_ms", percentile(hostTimes, 1)},
                    {"note",
                     "OS CPU/private-memory/handle trends every ten seconds. GPU timestamps are bounded initial "
                     "windows, not utilization. Descriptor GPU accounting includes host pools; host DXGI counters "
                     "exclude worker driver allocations. No driver/DWM fault simulation."}};
    atomicJson(progressPath, {{"state", "passed"}, {"seconds", int(seconds)}, {"result", report}});
    return report;
}
