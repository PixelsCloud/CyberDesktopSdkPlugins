#pragma once

#include <QFuture>
#include <QList>
#include <QPromise>
#include <QString>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include "libraries/task-runtime/TaskScope.h"

namespace cybertasks {

enum class Domain { Cpu, Io, Network };
enum class Priority { Interactive, Normal, Maintenance };

struct TaskOptions {
    Priority priority = Priority::Normal;
    QString serialKey;
    QString replacementKey;
    Cancellation cancellation;
    bool discardOnShutdown = false;
    // Thread-safe, nonblocking cancellation request. Capture owned/weak state,
    // never a UI object. Completion retains its typed result.
    std::function<void()> requestStop;
};

struct Limits {
    int cpuThreads = 2;
    int ioThreads = 2;
    int outstandingPerDomain = 64;
    int expiryMilliseconds = 5000;
    int networkThreads = 2;
};

struct Stats {
    uint64_t accepted = 0;
    uint64_t rejected = 0;
    uint64_t completed = 0;
    uint64_t peakOutstanding = 0;
    int outstanding = 0;
    int running = 0;
    int peakRunning = 0;
    uint64_t queueMicroseconds = 0;
    uint64_t executionMicroseconds = 0;
    uint64_t replaced = 0;
    uint64_t stopFailures = 0;
};

struct TaskDescription {
    uint64_t id = 0;
    QString name;
    QString serialKey;
    Priority priority = Priority::Normal;
    bool running = false;
};

// Own one instance per application. No worker starts until a task is admitted.
// Workers must not synchronously wait for child tasks in this runtime.
class Runtime final {
public:
    explicit Runtime(Limits limits = {});
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    template <class Function>
    auto submit(Domain domain, QString name, Function function, TaskOptions options = {})
        -> std::optional<QFuture<std::invoke_result_t<Function>>> {
        using Result = std::invoke_result_t<Function>;
        auto promise = std::make_shared<QPromise<Result>>();
        promise->start();
        auto future = promise->future();
        auto work = [promise, cancellation = options.cancellation,
                     function = std::move(function)](bool discarded) mutable {
            try {
                if (discarded || cancellation.canceled()) {
                    promise->future().cancel();
                }
                if (!promise->isCanceled()) {
                    if constexpr (std::is_void_v<Result>) {
                        function();
                    } else {
                        auto result = function();
                        if (!cancellation.canceled()) {
                            promise->addResult(std::move(result));
                        }
                    }
                    if (cancellation.canceled()) {
                        promise->future().cancel();
                    }
                }
            } catch (...) {
                if (cancellation.canceled()) {
                    promise->future().cancel();
                } else {
                    promise->setException(std::current_exception());
                }
            }
            promise->finish();
        };
        if (!enqueue(domain, std::move(name), std::move(options), std::move(work))) {
            future.cancel();
            promise->finish();
            return std::nullopt;
        }
        return future;
    }

    Stats stats(Domain domain) const;
    QList<TaskDescription> tasks(Domain domain) const;
    void stopAccepting();
    // Call during ordered application teardown, before Qt resources disappear.
    // This drains admitted tasks; it does not forcibly terminate running work.
    void drain();
    bool idle() const;

private:
    bool enqueue(Domain domain, QString name, TaskOptions options, std::function<void(bool)> work);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// First access must be on the Qt application thread. Owned by that application.
Runtime& applicationRuntime();

}  // namespace cybertasks
