#include "libraries/task-runtime/Runtime.h"

#include <QCoreApplication>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <vector>

namespace cybertasks {
namespace {
using Clock = std::chrono::steady_clock;

uint64_t micros(Clock::duration duration) {
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(duration).count());
}

size_t indexOf(Domain domain) {
    switch (domain) {
        case Domain::Cpu:
            return 0;
        case Domain::Io:
            return 1;
        case Domain::Network:
            return 2;
    }
    throw std::invalid_argument("Invalid task domain");
}

class ApplicationRuntime final : public QObject {
public:
    explicit ApplicationRuntime(QCoreApplication* application);
    Runtime runtime;
};

ApplicationRuntime::ApplicationRuntime(QCoreApplication* application) : QObject(application) {
    QObject::connect(application, &QCoreApplication::aboutToQuit, this, [this] {
        runtime.stopAccepting();
    });
}
}  // namespace

struct Runtime::Impl {
    using StopRequest = std::shared_ptr<std::function<void()>>;

    struct Job {
        QString name;
        TaskOptions options;
        std::function<void(bool)> work;
        StopRequest stop;
        Clock::time_point queued;
        uint64_t sequence = 0;
    };

    struct Pool {
        QThreadPool threads;
        Stats stats;
        std::array<std::deque<Job>, 3> queues;
        QSet<QString> activeKeys;
        QHash<uint64_t, TaskDescription> activeTasks;
        QHash<uint64_t, StopRequest> activeStops;
        int pumps = 0;
        int limit = 0;
        unsigned preferred = 0;
        int backgroundRunning = 0;
    };

    std::array<Pool, 3> pools;
    mutable std::mutex mutex;
    int capacity = 0;
    bool stopping = false;
    uint64_t next = 0;

    std::optional<Job> take(Pool& pool, size_t index) {
        // After eight priority selections, select the oldest runnable task.
        // This bounds starvation without spawning or blocking a thread per key.
        const bool aged = pool.preferred >= 8;
        int lane = -1;
        size_t position = 0;
        uint64_t oldest = std::numeric_limits<uint64_t>::max();
        for (int i = 0; i < 3; ++i) {
            if (index == 1 && pool.limit > 1 && i != int(Priority::Interactive) &&
                pool.backgroundRunning >= pool.limit - 1) {
                continue;
            }
            auto& queue = pool.queues[i];
            for (size_t j = 0; j < queue.size(); ++j) {
                const auto& job = queue[j];
                if (!job.options.serialKey.isEmpty() && pool.activeKeys.contains(job.options.serialKey)) {
                    continue;
                }
                if (!job.options.serialKey.isEmpty()) {
                    bool older = false;
                    for (const auto& otherQueue : pool.queues) {
                        older |= std::any_of(otherQueue.begin(), otherQueue.end(), [&](const auto& other) {
                            return other.sequence < job.sequence && other.options.serialKey == job.options.serialKey;
                        });
                    }
                    if (older) {
                        continue;
                    }
                }
                if (lane < 0 || (aged && job.sequence < oldest)) {
                    lane = i;
                    position = j;
                    oldest = job.sequence;
                }
                break;
            }
            if (lane >= 0 && !aged) {
                break;
            }
        }
        if (lane < 0) {
            return std::nullopt;
        }
        auto& queue = pool.queues[lane];
        Job job = std::move(queue[position]);
        queue.erase(queue.begin() + position);
        pool.preferred = aged ? 0 : pool.preferred + 1;
        if (!job.options.serialKey.isEmpty()) {
            pool.activeKeys.insert(job.options.serialKey);
        }
        ++pool.stats.running;
        pool.backgroundRunning += job.options.priority != Priority::Interactive;
        pool.activeTasks.insert(job.sequence,
                                {job.sequence, job.name, job.options.serialKey, job.options.priority, true});
        if (job.stop) {
            pool.activeStops.insert(job.sequence, job.stop);
        }
        pool.stats.peakRunning = std::max(pool.stats.peakRunning, pool.stats.running);
        pool.stats.queueMicroseconds += micros(Clock::now() - job.queued);
        return job;
    }

    void pump(size_t index) {
        for (;;) {
            std::optional<Job> job;
            {
                std::lock_guard guard(mutex);
                job = take(pools[index], index);
                if (!job) {
                    --pools[index].pumps;
                    return;
                }
            }
            const auto started = Clock::now();
            job->work(false);
            {
                std::lock_guard guard(mutex);
                auto& pool = pools[index];
                pool.activeKeys.remove(job->options.serialKey);
                pool.activeTasks.remove(job->sequence);
                pool.activeStops.remove(job->sequence);
                --pool.stats.running;
                pool.backgroundRunning -= job->options.priority != Priority::Interactive;
                --pool.stats.outstanding;
                ++pool.stats.completed;
                pool.stats.executionMicroseconds += micros(Clock::now() - started);
            }
            // Captured application state is released outside the queue lock.
        }
    }
};

Runtime::Runtime(Limits limits) : impl_(std::make_unique<Impl>()) {
    if (limits.cpuThreads < 1 || limits.ioThreads < 1 || limits.networkThreads < 1 || limits.outstandingPerDomain < 1 ||
        limits.expiryMilliseconds < 0) {
        throw std::invalid_argument("Invalid task runtime limits");
    }
    impl_->capacity = limits.outstandingPerDomain;
    impl_->pools[0].limit = limits.cpuThreads;
    impl_->pools[0].threads.setMaxThreadCount(limits.cpuThreads);
    impl_->pools[1].limit = limits.ioThreads;
    impl_->pools[1].threads.setMaxThreadCount(limits.ioThreads);
    impl_->pools[2].limit = limits.networkThreads;
    impl_->pools[2].threads.setMaxThreadCount(limits.networkThreads);
    impl_->pools[0].threads.setObjectName("CyberTasks.CPU");
    impl_->pools[1].threads.setObjectName("CyberTasks.IO");
    impl_->pools[2].threads.setObjectName("CyberTasks.Network");
    for (auto& pool : impl_->pools) {
        pool.threads.setExpiryTimeout(limits.expiryMilliseconds);
    }
}

Runtime::~Runtime() {
    drain();
}

bool Runtime::enqueue(Domain domain, QString name, TaskOptions options, std::function<void(bool)> work) {
    const auto index = indexOf(domain);
    if (options.priority < Priority::Interactive || options.priority > Priority::Maintenance) {
        throw std::invalid_argument("Invalid task priority");
    }
    std::vector<Impl::Job> retired;
    bool accepted = false;
    auto stop = options.requestStop ? std::make_shared<std::function<void()>>(std::move(options.requestStop)) : nullptr;
    {
        std::lock_guard lock(impl_->mutex);
        auto& pool = impl_->pools[index];
        if (!impl_->stopping && !name.isEmpty()) {
            if (!options.replacementKey.isEmpty()) {
                for (auto& queue : pool.queues) {
                    for (auto it = queue.begin(); it != queue.end();) {
                        if (it->options.replacementKey == options.replacementKey) {
                            retired.push_back(std::move(*it));
                            it = queue.erase(it);
                            --pool.stats.outstanding;
                            ++pool.stats.completed;
                            ++pool.stats.replaced;
                        } else {
                            ++it;
                        }
                    }
                }
            }
            const auto reserve = impl_->capacity >= 16 ? std::min(8, impl_->capacity / 4) : 0;
            const auto admittedLimit =
                options.priority == Priority::Interactive ? impl_->capacity : impl_->capacity - reserve;
            if (pool.stats.outstanding < admittedLimit) {
                const auto lane = size_t(options.priority);
                pool.queues[lane].push_back({std::move(name), std::move(options), std::move(work), std::move(stop),
                                             Clock::now(), impl_->next++});
                ++pool.stats.accepted;
                ++pool.stats.outstanding;
                pool.stats.peakOutstanding = std::max(pool.stats.peakOutstanding, uint64_t(pool.stats.outstanding));
                if (pool.pumps < pool.limit) {
                    ++pool.pumps;
                    pool.threads.start([this, index] {
                        impl_->pump(index);
                    });
                }
                accepted = true;
            }
        }
        if (!accepted) {
            ++pool.stats.rejected;
        }
    }
    for (auto& job : retired) {
        job.work(true);
    }
    return accepted;
}

Stats Runtime::stats(Domain domain) const {
    std::lock_guard lock(impl_->mutex);
    return impl_->pools[indexOf(domain)].stats;
}

QList<TaskDescription> Runtime::tasks(Domain domain) const {
    std::lock_guard lock(impl_->mutex);
    const auto& pool = impl_->pools[indexOf(domain)];
    QList<TaskDescription> result;
    result.reserve(pool.stats.outstanding);
    for (const auto& task : pool.activeTasks) {
        result.append(task);
    }
    for (const auto& queue : pool.queues) {
        for (const auto& job : queue) {
            result.append({job.sequence, job.name, job.options.serialKey, job.options.priority, false});
        }
    }
    return result;
}

void Runtime::stopAccepting() {
    std::vector<Impl::Job> retired;
    std::vector<std::pair<size_t, Impl::StopRequest>> stops;
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->stopping) {
            return;
        }
        impl_->stopping = true;
        for (size_t index = 0; index < impl_->pools.size(); ++index) {
            auto& pool = impl_->pools[index];
            for (const auto& stop : pool.activeStops) {
                stops.emplace_back(index, stop);
            }
            for (auto& queue : pool.queues) {
                for (auto it = queue.begin(); it != queue.end();) {
                    if (it->stop) {
                        stops.emplace_back(index, it->stop);
                    }
                    if (it->options.discardOnShutdown) {
                        retired.push_back(std::move(*it));
                        it = queue.erase(it);
                        --pool.stats.outstanding;
                        ++pool.stats.completed;
                    } else {
                        ++it;
                    }
                }
            }
        }
    }
    // Never invoke cancellation while holding the admission mutex or join a
    // worker from a hook. Requests stay alive if the job completes meanwhile.
    for (const auto& [index, stop] : stops) {
        try {
            (*stop)();
        } catch (...) {
            std::lock_guard lock(impl_->mutex);
            ++impl_->pools[index].stats.stopFailures;
        }
    }
    for (auto& job : retired) {
        job.work(true);
    }
}

bool Runtime::idle() const {
    std::lock_guard lock(impl_->mutex);
    return std::all_of(impl_->pools.begin(), impl_->pools.end(), [](const auto& pool) {
        return pool.stats.outstanding == 0 && pool.pumps == 0;
    });
}

void Runtime::drain() {
    stopAccepting();
    for (auto& pool : impl_->pools) {
        pool.threads.waitForDone();
    }
}

Runtime& applicationRuntime() {
    auto* app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread()) {
        throw std::logic_error("Application task runtime must be acquired on the application thread");
    }
    for (auto* child : app->children()) {
        if (auto* owner = dynamic_cast<ApplicationRuntime*>(child)) {
            return owner->runtime;
        }
    }
    return (new ApplicationRuntime(app))->runtime;
}

}  // namespace cybertasks
