#include "libraries/task-runtime/PeriodicTask.h"

#include <QObject>
#include <QPointer>
#include <QThread>
#include <stdexcept>
#include <utility>

#include "libraries/task-runtime/PeriodicScheduler.h"

namespace cybertasks {
struct PeriodicTask::Impl {
    QPointer<QObject> owner;
    QPointer<PeriodicScheduler> scheduler;
    QMetaObject::Connection destroyed;
    uint64_t token = 0;
};

PeriodicTask::PeriodicTask(QObject& owner, uint32_t interval, QString name, std::function<void()> callback)
    : impl_(std::make_unique<Impl>()) {
    impl_->owner = &owner;
    impl_->scheduler = &applicationPeriodicUpdates();
    if (owner.thread() != QThread::currentThread() || !callback) {
        throw std::invalid_argument("Periodic UI task requires a UI-thread owner and callback");
    }
    const QPointer<QObject> guard(&owner);
    impl_->token = impl_->scheduler->subscribe(
        interval,
        [guard, callback = std::move(callback)](uint64_t) {
            if (!guard) {
                return false;
            }
            callback();
            return bool(guard);
        },
        true, std::move(name));
    impl_->destroyed = QObject::connect(&owner, &QObject::destroyed, impl_->scheduler,
                                        [scheduler = impl_->scheduler, token = impl_->token] {
                                            if (scheduler) {
                                                scheduler->cancel(token);
                                            }
                                        });
}

PeriodicTask::~PeriodicTask() {
    QObject::disconnect(impl_->destroyed);
    if (impl_->scheduler) {
        impl_->scheduler->cancel(impl_->token);
    }
}

void PeriodicTask::start() {
    if (!isActive() && impl_->owner && impl_->scheduler) {
        impl_->scheduler->pause(impl_->token, false);
    }
}

void PeriodicTask::stop() {
    if (impl_->scheduler) {
        impl_->scheduler->pause(impl_->token, true);
    }
}

int PeriodicTask::remainingTime() const {
    return impl_->owner && impl_->scheduler ? impl_->scheduler->remainingTime(impl_->token) : -1;
}

bool PeriodicTask::isActive() const {
    return impl_->owner && impl_->scheduler && impl_->scheduler->active(impl_->token);
}
}  // namespace cybertasks
