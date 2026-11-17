#include "runtime/scene3d/RecoveryTests.h"

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonObject>
#include <QSize>
#include <QString>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

#include "runtime/scene3d/Session.h"

namespace {
using cd::scene3d::Session;
using Microsoft::WRL::ComPtr;

void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

template <class Condition, class Tick>
void until(Condition condition, Tick tick, int milliseconds = 25000) {
    QElapsedTimer deadline;
    deadline.start();
    while (!condition()) {
        require(deadline.elapsed() < milliseconds, "Scene3D recovery test deadline exceeded");
        tick();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(2);
    }
}

void pump(int milliseconds) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < milliseconds) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(2);
    }
}

bool pending(const Session& scene) {
    return scene.snapshot().value("restartPending").toBool();
}

void faultWorker(Session& scene, const QString& fault) {
    scene.workerOverride = QCoreApplication::applicationDirPath() + "/cd_scene3d_fault_worker.exe";
    scene.injectedFault = fault;
}
}  // namespace

QJsonObject runScene3DRecoveryTests() {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level;
    require(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                        nullptr, 0, D3D11_SDK_VERSION, &device, &level, &context)),
            "Recovery test GPU unavailable");
    const QJsonObject options{{"fps", 30}, {"animate", false}, {"interactive", true}, {"paused", true},
                              {"yaw", .4}, {"pitch", .3},      {"distance", 4.1}};
    auto adopt = [&](Session& scene) {
        scene.texture(device.Get(), context.Get(), {192, 192});
        context->Flush();
    };
    auto ready = [&](Session& scene) {
        until(
            [&] {
                return scene.state() == 2;
            },
            [&] {
                adopt(scene);
            });
    };
    QJsonObject report;
    std::unique_ptr<Session> stable;
    QElapsedTimer stableTime;
    Session survivor;
    survivor.configure("builtin:orbit", options);
    ready(survivor);
    {
        stable = std::make_unique<Session>();
        auto& scene = *stable;
        faultWorker(scene, "delayed-crash");
        scene.configure("builtin:physics", options);
        ready(scene);
        const auto checkpoint = scene.snapshot();
        require(!checkpoint.value("world").toObject().value("entities").toArray().isEmpty(),
                "Recovery checkpoint has no world entities");
        const auto epoch = checkpoint.value("epoch").toString();
        until(
            [&] {
                return pending(scene);
            },
            [&] {
                adopt(scene);
                adopt(survivor);
            });
        require(scene.snapshot().value("restartAttempts").toInt() == 1 && !scene.canRetry(),
                "Crash did not schedule one bounded automatic restart");
        scene.injectedFault.clear();
        ready(scene);
        const auto restored = scene.snapshot();
        require(restored.value("epoch").toString() != epoch, "Replacement reused a stale GPU epoch");
        require(std::abs(restored.value("yaw").toDouble() - checkpoint.value("yaw").toDouble()) < .001 &&
                    std::abs(restored.value("distance").toDouble() - checkpoint.value("distance").toDouble()) < .001,
                "Automatic recovery lost the camera");
        require(restored.value("world").toObject().value("entities") ==
                    checkpoint.value("world").toObject().value("entities"),
                "Automatic recovery lost synchronized entity poses or velocities");
        require(restored.value("activeTimers").toInt() == 0,
                "Recovered static scene retained a recovery/health polling timer");
        require(survivor.state() == 2, "Crash recovery damaged an independent scene");
        report["crash_checkpoint"] = restored;
        stableTime.start();
    }
    pump(200);
    {
        Session scene;
        faultWorker(scene, "delayed-hang");
        auto animated = options;
        animated["paused"] = false;
        animated["animate"] = true;
        scene.configure("builtin:orbit", animated);
        ready(scene);
        QElapsedTimer timeout;
        timeout.start();
        until(
            [&] {
                return pending(scene);
            },
            [&] {
                adopt(scene);
                adopt(survivor);
            },
            15000);
        require(scene.snapshot().value("message").toString().contains("timed out"),
                "Hung renderer was not detected by its progress deadline");
        scene.injectedFault.clear();
        ready(scene);
        require(timeout.elapsed() < 15000 && survivor.state() == 2, "Hang recovery exceeded its isolation boundary");
        report["hang_recovered_ms"] = timeout.elapsed();
        scene.stop();
    }
    pump(200);
    {
        Session scene;
        faultWorker(scene, "crash");
        scene.configure("builtin:orbit", options);
        QJsonArray delays;
        int observed = 0;
        until(
            [&] {
                return scene.canRetry();
            },
            [&] {
                adopt(scene);
                adopt(survivor);
                const auto state = scene.snapshot();
                const int attempts = state.value("restartAttempts").toInt();
                if (pending(scene) && attempts != observed) {
                    delays.append(state.value("restartDelayMs"));
                    observed = attempts;
                }
            },
            30000);
        require(delays == QJsonArray{1000, 3000, 10000}, "Automatic restart backoff or attempt limit changed");
        require(scene.snapshot().value("restartAttempts").toInt() == 3 &&
                    scene.snapshot().value("activeTimers").toInt() == 0 && !pending(scene),
                "Repeated crashes left a restart loop or timer running");
        scene.setPaused(true);
        auto hiddenOptions = options;
        hiddenOptions["paused"] = true;
        scene.configure("builtin:orbit", hiddenOptions, false);
        pump(4300);
        scene.setPaused(false);
        scene.configure("builtin:orbit", options, false);
        adopt(scene);
        require(scene.canRetry() && scene.state() == 3, "Visibility toggling bypassed the retry limit");
        scene.injectedFault.clear();
        require(scene.retry() && !scene.retry(), "Manual retry was unavailable or admitted duplicate retries");
        ready(scene);
        require(scene.snapshot().value("restartAttempts").toInt() == 0,
                "Manual retry did not reset the failure budget");
        report["bounded_backoff_ms"] = delays;
        report["manual_retry"] = scene.snapshot();
        scene.stop();
    }
    pump(200);
    for (const auto action : {QString("hide"), QString("stop"), QString("configure"), QString("destroy")}) {
        auto scene = std::make_unique<Session>();
        faultWorker(*scene, "crash");
        scene->configure("builtin:orbit", options);
        until(
            [&] {
                return pending(*scene);
            },
            [&] {
                adopt(*scene);
            });
        scene->injectedFault.clear();
        if (action == "hide") {
            scene->setPaused(true);
            auto hiddenOptions = options;
            hiddenOptions["paused"] = true;
            scene->configure("builtin:orbit", hiddenOptions, false);
            pump(4300);
            require(scene->snapshot().value("pid").toInt() == 0 && pending(*scene) &&
                        scene->snapshot().value("activeTimers").toInt() == 0,
                    "Hidden scene restarted or retained polling during backoff");
            scene->setPaused(false);
            scene->configure("builtin:orbit", options, false);
            ready(*scene);
        } else if (action == "stop") {
            scene->stop();
            pump(1200);
            require(scene->state() == 0 && !pending(*scene) && scene->snapshot().value("activeTimers").toInt() == 0,
                    "Stopped scene was resurrected by recovery");
        } else if (action == "configure") {
            scene->configure("builtin:morph", options);
            ready(*scene);
            pump(1200);
            require(!pending(*scene) && scene->snapshot().value("restartAttempts").toInt() == 0,
                    "Configuration replacement retained the previous recovery");
        } else {
            scene.reset();
            pump(1200);
        }
        report[action + "_cancellation"] = true;
        scene.reset();
        pump(100);
    }
    {
        Session scene;
        scene.configure(QCoreApplication::applicationDirPath() + "/missing-scene3d-recovery.glb", options);
        until(
            [&] {
                return scene.canRetry();
            },
            [&] {
                adopt(scene);
            });
        require(!pending(scene) && scene.snapshot().value("restartAttempts").toInt() == 0,
                "Invalid model entered an automatic restart loop");
        scene.configure("builtin:orbit", options);
        ready(scene);
        report["permanent_error_manual_fix"] = true;
        scene.stop();
    }
    survivor.stop();
    // Keep this recovered static scene alive while the other fault cases run.
    // Healthy uptime resets the burst budget without a resident reset timer.
    pump(int(std::max<qint64>(0, 60200 - stableTime.elapsed())));
    const auto previous = stable->snapshot();
    require(previous.value("restartAttempts").toInt() == 1 && previous.value("activeTimers").toInt() == 0,
            "Stable scene unexpectedly reset attempts using a resident timer");
    const auto pid = DWORD(previous.value("pid").toInteger());
    require(pid && pid != GetCurrentProcessId(), "Missing owned test worker identity");
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    Handle owned(OpenProcess(PROCESS_TERMINATE, FALSE, pid), &CloseHandle);
    require(owned && TerminateProcess(owned.get(), 1), "Cannot stop the owned recovery test worker");
    until(
        [&] {
            return pending(*stable);
        },
        [&] {
            adopt(*stable);
        });
    require(stable->snapshot().value("restartAttempts").toInt() == 1,
            "Stable uptime did not reset the next recovery burst budget");
    ready(*stable);
    report["stable_budget_reset"] = true;
    stable->stop();
    stable.reset();
    pump(200);
    report["independent_scene_survived"] = true;
    return report;
}
