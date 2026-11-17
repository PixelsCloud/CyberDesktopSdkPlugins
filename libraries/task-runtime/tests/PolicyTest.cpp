#include <QCoreApplication>
#include <QSemaphore>
#include <algorithm>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "libraries/task-runtime/Runtime.h"
#include "libraries/task-runtime/Submit.h"

namespace {
void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void fairness() {
    QSemaphore entered, release;
    std::vector<int> order;
    cybertasks::Runtime runtime({1, 1, 32, 100});
    auto first = runtime.submit(cybertasks::Domain::Cpu, "block", [&] {
        entered.release();
        release.tryAcquire(1, 3000);
    });
    require(first.has_value() && entered.tryAcquire(1, 3000), "Priority fixture entered");
    cybertasks::TaskOptions low;
    low.priority = cybertasks::Priority::Maintenance;
    require(runtime
                .submit(
                    cybertasks::Domain::Cpu, "maintenance",
                    [&] {
                        order.push_back(0);
                    },
                    low)
                .has_value(),
            "Maintenance admitted");
    cybertasks::TaskOptions high;
    high.priority = cybertasks::Priority::Interactive;
    for (int i = 1; i <= 20; ++i) {
        require(runtime
                    .submit(
                        cybertasks::Domain::Cpu, "interactive",
                        [&, i] {
                            order.push_back(i);
                        },
                        high)
                    .has_value(),
                "Interactive admitted");
    }
    release.release();
    runtime.drain();
    require(order.size() == 21 && order.front() == 1, "Interactive work runs ahead of maintenance");
    const auto position = std::find(order.begin(), order.end(), 0) - order.begin();
    require(position <= 8, "Maintenance is not starved by interactive tasks");
}

void serialAndReplace() {
    QSemaphore entered, release;
    std::atomic_int active = 0, overlap = 0, calls = 0;
    cybertasks::Runtime runtime({2, 1, 8, 100});
    cybertasks::TaskOptions options;
    options.serialKey = "fixture.resource";
    auto first = runtime.submit(
        cybertasks::Domain::Cpu, "first",
        [&] {
            ++active;
            entered.release();
            release.tryAcquire(1, 3000);
            --active;
        },
        options);
    require(first.has_value() && entered.tryAcquire(1, 3000), "Serial fixture entered");
    options.replacementKey = "fixture.latest";
    auto old = runtime.submit(
        cybertasks::Domain::Cpu, "old",
        [&] {
            ++calls;
        },
        options);
    auto latest = runtime.submit(
        cybertasks::Domain::Cpu, "latest",
        [&] {
            if (++active != 1) {
                ++overlap;
            }
            ++calls;
            --active;
        },
        options);
    auto unrelated = runtime.submit(cybertasks::Domain::Cpu, "unrelated", [] {
        return 42;
    });
    require(old.has_value() && latest.has_value() && unrelated.has_value() && unrelated->result() == 42,
            "Unrelated work bypasses a busy serial resource without occupying a blocked worker");
    old->waitForFinished();
    require(old->isCanceled(), "Replacing queued work settles the superseded future");
    release.release();
    runtime.drain();
    require(calls == 1 && overlap == 0 && runtime.stats(cybertasks::Domain::Cpu).replaced == 1,
            "Latest request runs exactly once and serial work never overlaps");
}

void scopesAndStop() {
    QSemaphore entered, release;
    std::atomic_int obsolete = 0, saved = 0;
    cybertasks::Runtime runtime({1, 1, 8, 100});
    auto first = runtime.submit(cybertasks::Domain::Cpu, "block", [&] {
        entered.release();
        release.tryAcquire(1, 3000);
    });
    require(first.has_value() && entered.tryAcquire(1, 3000), "Scope fixture entered");
    cybertasks::TaskScope scope;
    cybertasks::TaskOptions scoped;
    scoped.cancellation = scope.token();
    auto canceled = runtime.submit(
        cybertasks::Domain::Cpu, "old-page",
        [&] {
            ++obsolete;
        },
        scoped);
    scope.renew();
    require(scoped.cancellation.canceled() && !scope.token().canceled(), "Renew invalidates only old page tokens");
    cybertasks::TaskOptions discard;
    discard.discardOnShutdown = true;
    auto preview = runtime.submit(
        cybertasks::Domain::Cpu, "preview",
        [&] {
            ++obsolete;
        },
        discard);
    auto write = runtime.submit(cybertasks::Domain::Cpu, "required-write", [&] {
        ++saved;
    });
    require(canceled.has_value() && preview.has_value() && write.has_value(), "Scope and stop jobs admitted");
    runtime.stopAccepting();
    preview->waitForFinished();
    require(preview->isCanceled() && !runtime.idle(),
            "Shutdown drops optional queued work while running work remains owned");
    release.release();
    runtime.drain();
    require(canceled->isCanceled() && obsolete == 0 && saved == 1 && runtime.idle(),
            "Canceled scopes do not run, required work completes, runtime becomes idle");
}

void ioIsolationAndAdmission() {
    QSemaphore entered, release;
    std::atomic_int backgroundCalls = 0;
    cybertasks::Runtime runtime({1, 2, 16, 100});
    auto disk = runtime.submit(cybertasks::Domain::Io, "disk.background", [&] {
        entered.release();
        release.tryAcquire(1, 3000);
    });
    require(disk.has_value() && entered.tryAcquire(1, 3000), "Disk background fixture entered");
    auto waiting = runtime.submit(cybertasks::Domain::Io, "disk.waiting", [&] {
        ++backgroundCalls;
    });
    cybertasks::TaskOptions interactive;
    interactive.priority = cybertasks::Priority::Interactive;
    auto ui = runtime.submit(
        cybertasks::Domain::Io, "disk.interactive",
        [] {
            return 42;
        },
        interactive);
    require(waiting.has_value() && ui.has_value() && ui->result() == 42 && backgroundCalls == 0,
            "Local IO reserves execution capacity for interaction");
    auto network = runtime.submit(cybertasks::Domain::Network, "network.independent", [] {
        return 7;
    });
    require(network.has_value() && network->result() == 7, "Network does not consume disk execution slots");
    const auto snapshot = runtime.tasks(cybertasks::Domain::Io);
    require(std::any_of(snapshot.begin(), snapshot.end(),
                        [](const auto& task) {
                            return task.name == "disk.waiting" && !task.running;
                        }),
            "Bounded task registry exposes queued task ownership");
    release.release();
    runtime.drain();
    require(backgroundCalls == 1, "Reserved capacity does not drop background work");
}

void fifoAdmissionAndRunningCancellation() {
    QSemaphore entered, release;
    std::vector<int> order;
    cybertasks::Runtime runtime({1, 1, 16, 100});
    auto blocker = runtime.submit(cybertasks::Domain::Cpu, "block", [&] {
        entered.release();
        release.tryAcquire(1, 3000);
    });
    require(blocker && entered.tryAcquire(1, 3000), "Admission fixture entered");
    cybertasks::TaskOptions serial;
    serial.priority = cybertasks::Priority::Maintenance;
    serial.serialKey = "store";
    require(runtime
                .submit(
                    cybertasks::Domain::Cpu, "write.first",
                    [&] {
                        order.push_back(1);
                    },
                    serial)
                .has_value(),
            "First serial write admitted");
    serial.priority = cybertasks::Priority::Interactive;
    require(runtime
                .submit(
                    cybertasks::Domain::Cpu, "write.second",
                    [&] {
                        order.push_back(2);
                    },
                    serial)
                .has_value(),
            "Second serial write admitted");
    for (int i = 0; i < 9; ++i) {
        require(runtime
                    .submit(cybertasks::Domain::Cpu, "background",
                            [] {
                            })
                    .has_value(),
                "Background reservation filled");
    }
    require(!runtime.submit(cybertasks::Domain::Cpu, "overflow",
                            [] {
                            }),
            "Background cannot consume interactive reserve");
    cybertasks::TaskOptions high;
    high.priority = cybertasks::Priority::Interactive;
    for (int i = 0; i < 4; ++i) {
        require(runtime
                    .submit(
                        cybertasks::Domain::Cpu, "reserved",
                        [] {
                        },
                        high)
                    .has_value(),
                "Interactive reserve admitted");
    }
    require(!runtime.submit(
                cybertasks::Domain::Cpu, "full",
                [] {
                },
                high),
            "Total admission remains bounded");
    release.release();
    runtime.drain();
    require(order == std::vector<int>({1, 2}), "Serial writes preserve FIFO even across priority levels");

    QSemaphore running, finish;
    cybertasks::Runtime cancelRuntime({1, 1, 4, 100});
    cybertasks::TaskScope scope;
    cybertasks::TaskOptions options;
    options.cancellation = scope.token();
    auto result = cancelRuntime.submit(
        cybertasks::Domain::Cpu, "closed-page",
        [&] {
            running.release();
            finish.tryAcquire(1, 3000);
            return 42;
        },
        options);
    require(result && running.tryAcquire(1, 3000), "Scoped work started");
    scope.cancel();
    finish.release();
    cancelRuntime.drain();
    require(result->isCanceled() && result->resultCount() == 0,
            "Closing owner suppresses a running task's late result");
}

void rejectedResultIsFailure() {
    auto& runtime = cybertasks::applicationRuntime();
    runtime.stopAccepting();
    bool executed = false;
    const auto result = cybertasks::runOr(
        cybertasks::Domain::Cpu, "closed",
        [] {
            return -1;
        },
        [&] {
            executed = true;
            return 42;
        });
    require(result.isFinished() && result.result() == -1 && !executed,
            "Rejected legacy adapter returns explicit failure without caller-running heavy work");
}

void cooperativeShutdown() {
    QSemaphore entered, release;
    std::atomic_int stops = 0;
    std::atomic_bool reentrantInspection = false;
    cybertasks::Runtime runtime({1, 1, 8, 100});
    cybertasks::TaskOptions options;
    options.requestStop = [&] {
        reentrantInspection = runtime.stats(cybertasks::Domain::Network).running == 1;
        ++stops;
        release.release();
    };
    auto result = runtime.submit(
        cybertasks::Domain::Network, "connection.awaiting-login",
        [&] {
            entered.release();
            return release.tryAcquire(1, 3000);
        },
        options);
    require(result && entered.tryAcquire(1, 3000), "Cancellable connection entered");
    runtime.stopAccepting();
    runtime.stopAccepting();
    runtime.drain();
    require(stops == 1 && reentrantInspection && result->result() && !result->isCanceled(),
            "Approved shutdown signals native cancellation once outside queue locks and preserves typed completion");

    QSemaphore failureEntered, failureRelease;
    cybertasks::Runtime failureRuntime({1, 1, 8, 100});
    cybertasks::TaskOptions throwing;
    throwing.requestStop = [] {
        throw std::runtime_error("stop hook fixture");
    };
    auto failure = failureRuntime.submit(
        cybertasks::Domain::Network, "faulty-stop-hook",
        [&] {
            failureEntered.release();
            return failureRelease.tryAcquire(1, 3000);
        },
        throwing);
    require(failure && failureEntered.tryAcquire(1, 3000), "Faulty cancellation fixture entered");
    failureRuntime.stopAccepting();
    failureRelease.release();
    failureRuntime.drain();
    require(failure->result() && failureRuntime.stats(cybertasks::Domain::Network).stopFailures == 1,
            "Cancellation hook failures are contained, counted and cannot break ordered drain");
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    try {
        fairness();
        serialAndReplace();
        scopesAndStop();
        ioIsolationAndAdmission();
        fifoAdmissionAndRunningCancellation();
        cooperativeShutdown();
        rejectedResultIsFailure();
        std::cout << "Task policies: priority/fairness, serial resources, latest request, scopes and shutdown passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
