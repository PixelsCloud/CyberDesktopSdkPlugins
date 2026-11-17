#pragma once

#include <QString>
#include <cstdint>
#include <functional>
#include <memory>

class QObject;

namespace cybertasks {
// UI-thread subscription. No dedicated timer; owner destruction revokes delivery.
class PeriodicTask final {
public:
    PeriodicTask(QObject& owner, uint32_t interval, QString name, std::function<void()> callback);
    ~PeriodicTask();
    PeriodicTask(const PeriodicTask&) = delete;
    PeriodicTask& operator=(const PeriodicTask&) = delete;
    void start();
    void stop();
    bool isActive() const;
    int remainingTime() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cybertasks
