#include "libraries/task-runtime/PeriodicTimer.h"

#include <algorithm>
#include <stdexcept>

#include "libraries/task-runtime/PeriodicTask.h"

namespace cybertasks {
PeriodicTimer::PeriodicTimer(QObject* parent) : QObject(parent) {}

PeriodicTimer::~PeriodicTimer() = default;

void PeriodicTimer::setInterval(int milliseconds) {
    if (milliseconds < 0) {
        throw std::invalid_argument("Periodic UI interval must be nonnegative");
    }
    if (milliseconds == interval_) {
        return;
    }
    const bool active = isActive();
    task_.reset();
    interval_ = milliseconds;
    if (active) {
        start();
    }
}

void PeriodicTimer::start() {
    if (!task_) {
        task_ = std::make_unique<PeriodicTask>(*this, std::max(1, interval_), objectName(), [this] {
            if (singleShot_) {
                stop();
            }
            emit timeout();
        });
    }
    task_->stop();
    task_->start();
}

void PeriodicTimer::start(int milliseconds) {
    setInterval(milliseconds);
    start();
}

void PeriodicTimer::stop() {
    if (task_) {
        task_->stop();
    }
}

bool PeriodicTimer::isActive() const {
    return task_ && task_->isActive();
}

int PeriodicTimer::interval() const {
    return interval_;
}

int PeriodicTimer::remainingTime() const {
    return task_ ? task_->remainingTime() : -1;
}

void PeriodicTimer::setSingleShot(bool singleShot) {
    singleShot_ = singleShot;
}
}  // namespace cybertasks
