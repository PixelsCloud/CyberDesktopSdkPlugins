#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace cybertasks {
struct PeriodicStats {
    uint64_t wakes = 0, deliveries = 0, failures = 0, lateMilliseconds = 0, timerArms = 0;
    size_t subscriptions = 0, active = 0, queued = 0;
    bool armed = false;
    uint64_t maximumCallbackMicroseconds = 0, overBudgetCallbacks = 0;
};

struct PeriodicRegistration {
    uint64_t token = 0;
    QString name;
    uint32_t interval = 0;
    bool paused = false;
    uint64_t deliveries = 0, executionMicroseconds = 0, maximumCallbackMicroseconds = 0, overBudgetCallbacks = 0;
};

// Application-owned UI scheduler. Cancelling a token synchronously revokes
// future delivery; the currently executing callback retains its own storage.
class PeriodicScheduler final : public QObject {
public:
    using Clock = std::function<uint64_t()>;
    using Callback = std::function<bool(uint64_t)>;

    explicit PeriodicScheduler(QObject* parent = nullptr, Clock clock = {});
    ~PeriodicScheduler() override;
    uint64_t subscribe(uint32_t interval, Callback callback, bool paused = false, QString name = {});
    void cancel(uint64_t token);
    void pause(uint64_t token, bool paused);
    bool active(uint64_t token) const;
    int remainingTime(uint64_t token) const;
    // Raises shorter subscription intervals to this cadence. Callbacks receive the
    // host clock, so animation speed is unchanged; only update frequency drops.
    void setMinimumInterval(uint32_t interval);
    uint32_t minimumInterval() const;
    void dispatchDue();
    PeriodicStats stats() const;
    QList<PeriodicRegistration> registrations() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

PeriodicScheduler& applicationPeriodicUpdates();
}  // namespace cybertasks
