#include "libraries/task-runtime/PeriodicScheduler.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <limits>
#include <queue>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cybertasks {
class PeriodicScheduler::Impl {
public:
    struct Entry {
        uint64_t token = 0, generation = 0, due = 0;
        uint32_t interval = 0;
        bool paused = false;
        Callback callback;
        QString name;
        uint64_t deliveries = 0, executionMicroseconds = 0, maximumCallbackMicroseconds = 0, overBudgetCallbacks = 0;
    };

    struct Deadline {
        uint64_t due, token, generation;

        bool operator>(const Deadline& other) const {
            return due != other.due ? due > other.due : token > other.token;
        }
    };

    Clock clock;
    QTimer timer;
    std::unordered_map<uint64_t, std::shared_ptr<Entry>> entries;
    std::priority_queue<Deadline, std::vector<Deadline>, std::greater<Deadline>> deadlines;
    PeriodicStats counters;
    uint64_t next = 1;
    uint64_t armedDue = 0;
    uint32_t minimum = 0;
    bool dispatching = false;

    Impl(PeriodicScheduler& owner, Clock value) : clock(std::move(value)) {
        if (!clock) {
            clock = [] {
                return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch())
                                    .count());
            };
        }
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &owner, [&owner] {
            owner.dispatchDue();
        });
    }

    uint32_t effective(const Entry& entry) const {
        return std::max(entry.interval, minimum);
    }

    uint64_t firstDue(uint32_t interval) const {
        const auto due = clock() + interval;
        // Align fast subscriptions without firing their first callback early.
        return interval < 100 ? ((due + interval - 1) / interval) * interval : due;
    }

    bool current(const Deadline& deadline) const {
        const auto found = entries.find(deadline.token);
        return found != entries.end() && !found->second->paused && found->second->generation == deadline.generation;
    }

    void prune() {
        while (!deadlines.empty() && !current(deadlines.top())) {
            deadlines.pop();
        }
    }

    void compact() {
        if (deadlines.size() <= std::max(size_t(64), entries.size() * 3)) {
            return;
        }
        decltype(deadlines) clean;
        for (const auto& [token, entry] : entries) {
            if (!entry->paused) {
                clean.push({entry->due, token, entry->generation});
            }
        }
        deadlines.swap(clean);
    }

    void arm() {
        if (dispatching) {
            return;
        }
        prune();
        if (deadlines.empty()) {
            timer.stop();
            return;
        }
        const auto now = clock(), due = deadlines.top().due;
        const int delay = due <= now ? 1 : int(std::min<uint64_t>(due - now, std::numeric_limits<int>::max()));
        const auto type = delay < 100 ? Qt::PreciseTimer : Qt::CoarseTimer;
        if (!timer.isActive() || armedDue != due || timer.timerType() != type) {
            timer.setTimerType(type);
            timer.start(delay);
            ++counters.timerArms;
            armedDue = due;
        }
    }
};

PeriodicScheduler::PeriodicScheduler(QObject* parent, Clock clock)
    : QObject(parent), impl_(std::make_unique<Impl>(*this, std::move(clock))) {}

PeriodicScheduler::~PeriodicScheduler() = default;

uint64_t PeriodicScheduler::subscribe(uint32_t interval, Callback callback, bool paused, QString name) {
    if (!interval || interval > uint32_t(std::numeric_limits<int>::max()) || !callback ||
        impl_->entries.size() >= 16384) {
        throw std::invalid_argument("Invalid plugin update subscription or capacity exceeded");
    }
    auto entry = std::make_shared<Impl::Entry>();
    entry->token = impl_->next++;
    entry->interval = interval;
    entry->due = impl_->firstDue(impl_->effective(*entry));
    entry->paused = paused;
    entry->callback = std::move(callback);
    entry->name = std::move(name);
    try {
        impl_->entries.emplace(entry->token, entry);
        if (!paused) {
            impl_->deadlines.push({entry->due, entry->token, entry->generation});
        }
    } catch (...) {
        impl_->entries.erase(entry->token);
        throw;
    }
    impl_->compact();
    impl_->arm();
    return entry->token;
}

void PeriodicScheduler::cancel(uint64_t token) {
    impl_->entries.erase(token);
    impl_->compact();
    impl_->arm();
}

void PeriodicScheduler::pause(uint64_t token, bool paused) {
    const auto found = impl_->entries.find(token);
    if (found == impl_->entries.end() || found->second->paused == paused) {
        return;
    }
    auto& entry = *found->second;
    ++entry.generation;
    entry.paused = paused;
    if (!paused) {
        entry.due = impl_->firstDue(impl_->effective(entry));
        impl_->deadlines.push({entry.due, entry.token, entry.generation});
    }
    impl_->compact();
    impl_->arm();
}

bool PeriodicScheduler::active(uint64_t token) const {
    const auto entry = impl_->entries.find(token);
    return entry != impl_->entries.end() && !entry->second->paused;
}

int PeriodicScheduler::remainingTime(uint64_t token) const {
    const auto entry = impl_->entries.find(token);
    if (entry == impl_->entries.end() || entry->second->paused) {
        return -1;
    }
    const auto now = impl_->clock();
    const auto due = entry->second->due;
    return due <= now ? 0 : int(std::min<uint64_t>(due - now, std::numeric_limits<int>::max()));
}

void PeriodicScheduler::setMinimumInterval(uint32_t interval) {
    interval = std::min<uint32_t>(interval, 1000);
    if (impl_->minimum == interval) {
        return;
    }
    impl_->minimum = interval;
    for (const auto& [token, entry] : impl_->entries) {
        if (entry->paused) {
            continue;
        }
        ++entry->generation;
        entry->due = impl_->firstDue(impl_->effective(*entry));
        impl_->deadlines.push({entry->due, token, entry->generation});
    }
    impl_->compact();
    impl_->arm();
}

uint32_t PeriodicScheduler::minimumInterval() const {
    return impl_->minimum;
}

void PeriodicScheduler::dispatchDue() {
    if (impl_->dispatching) {
        return;
    }
    impl_->timer.stop();
    impl_->dispatching = true;
    ++impl_->counters.wakes;
    const auto batchNow = impl_->clock();
    QElapsedTimer work;
    work.start();
    unsigned delivered = 0;
    impl_->prune();
    while (!impl_->deadlines.empty() && impl_->deadlines.top().due <= batchNow && delivered < 256) {
        const auto deadline = impl_->deadlines.top();
        impl_->deadlines.pop();
        const auto entry = impl_->entries.at(deadline.token);
        const auto now = impl_->clock();
        impl_->counters.lateMilliseconds += now > deadline.due ? now - deadline.due : 0;
        ++impl_->counters.deliveries;
        ++delivered;
        bool keep = false;
        const auto callbackStarted = work.nsecsElapsed();
        try {
            keep = entry->callback(now);
        } catch (...) {
            ++impl_->counters.failures;
        }
        const auto callbackMicroseconds = uint64_t((work.nsecsElapsed() - callbackStarted) / 1000);
        ++entry->deliveries;
        entry->executionMicroseconds += callbackMicroseconds;
        entry->maximumCallbackMicroseconds = std::max(entry->maximumCallbackMicroseconds, callbackMicroseconds);
        entry->overBudgetCallbacks += callbackMicroseconds > 2000;
        impl_->counters.maximumCallbackMicroseconds =
            std::max(impl_->counters.maximumCallbackMicroseconds, callbackMicroseconds);
        impl_->counters.overBudgetCallbacks += callbackMicroseconds > 2000;
        const auto found = impl_->entries.find(deadline.token);
        if (found != impl_->entries.end() && found->second == entry && entry->generation == deadline.generation) {
            if (!keep) {
                impl_->entries.erase(found);
            } else if (!entry->paused) {
                const auto finished = impl_->clock();
                const auto interval = impl_->effective(*entry);
                const auto missed = finished >= deadline.due ? (finished - deadline.due) / interval + 1 : 1;
                // A callback can trigger heap compaction and reinsert its own
                // previous deadline. Retire that generation before rescheduling.
                ++entry->generation;
                entry->due = deadline.due + missed * interval;
                impl_->deadlines.push({entry->due, entry->token, entry->generation});
            }
        }
        impl_->prune();
        if (work.nsecsElapsed() >= 2000000) {
            break;
        }
    }
    impl_->dispatching = false;
    impl_->arm();
}

PeriodicStats PeriodicScheduler::stats() const {
    auto result = impl_->counters;
    result.subscriptions = impl_->entries.size();
    result.queued = impl_->deadlines.size();
    result.armed = impl_->timer.isActive();
    for (const auto& [token, entry] : impl_->entries) {
        result.active += !entry->paused;
    }
    return result;
}

QList<PeriodicRegistration> PeriodicScheduler::registrations() const {
    QList<PeriodicRegistration> result;
    result.reserve(impl_->entries.size());
    for (const auto& [token, entry] : impl_->entries) {
        result.append({token, entry->name, entry->interval, entry->paused, entry->deliveries,
                       entry->executionMicroseconds, entry->maximumCallbackMicroseconds, entry->overBudgetCallbacks});
    }
    return result;
}

PeriodicScheduler& applicationPeriodicUpdates() {
    auto* app = QCoreApplication::instance();
    if (!app || app->thread() != QThread::currentThread()) {
        throw std::logic_error("Plugin UI updates require the application's owner thread");
    }
    for (auto* child : app->children()) {
        if (auto* updates = dynamic_cast<PeriodicScheduler*>(child);
            updates && updates->objectName() == "applicationPeriodicUpdates") {
            return *updates;
        }
    }
    // The application owns this QObject, including its one scheduling timer.
    auto* updates = new PeriodicScheduler(app);
    updates->setObjectName("applicationPeriodicUpdates");
    return *updates;
}
}  // namespace cybertasks
