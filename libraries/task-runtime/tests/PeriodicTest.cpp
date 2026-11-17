#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>

#include "libraries/task-runtime/PeriodicScheduler.h"
#include "libraries/task-runtime/PeriodicTask.h"
#include "libraries/task-runtime/PeriodicTimer.h"

namespace {
void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void settle(int ms) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        auto& scheduler = cybertasks::applicationPeriodicUpdates();
        require(!scheduler.stats().armed, "Idle scheduler must not wake");
        auto owner = std::make_unique<QObject>();
        int calls = 0;
        auto task = std::make_unique<cybertasks::PeriodicTask>(*owner, 10, "fixture.refresh", [&] {
            ++calls;
        });
        settle(20);
        require(calls == 0 && !scheduler.stats().armed, "Inactive registrations must not arm a timer");
        require(scheduler.registrations().size() == 1 && scheduler.registrations().first().name == "fixture.refresh" &&
                    scheduler.registrations().first().paused,
                "Registry exposes ownership label, cadence and pause state");
        task->start();
        settle(50);
        require(calls > 0 && task->isActive(), "Active task delivers through shared timer");
        task->stop();
        const auto stoppedCalls = calls;
        settle(30);
        require(calls == stoppedCalls && !scheduler.stats().armed, "Last paused task disarms timer");
        task->start();
        owner.reset();
        settle(30);
        require(calls == stoppedCalls && !task->isActive() && scheduler.stats().subscriptions == 0,
                "Owner destruction synchronously revokes delivery");
        task.reset();

        uint64_t now = 1000;
        cybertasks::PeriodicScheduler clocked(nullptr, [&] {
            return now;
        });
        unsigned overdue = 0;
        clocked.subscribe(100, [&](uint64_t) {
            ++overdue;
            return true;
        });
        now += 100000;
        clocked.dispatchDue();
        clocked.dispatchDue();
        require(overdue == 1, "Resume skips missed periods without replay storm");
        auto broken = clocked.subscribe(10, [](uint64_t) -> bool {
            throw std::runtime_error("fixture");
        });
        now += 10;
        clocked.dispatchDue();
        require(clocked.stats().failures == 1, "Callback failure removes registration");
        clocked.cancel(broken);
        uint64_t budgetNow = 0;
        cybertasks::PeriodicScheduler budget(nullptr, [&] {
            return budgetNow;
        });
        int budgetCalls = 0;
        for (int i = 0; i < 2; ++i) {
            budget.subscribe(10, [&](uint64_t) {
                ++budgetCalls;
                QThread::msleep(4);
                return false;
            });
        }
        budgetNow = 10;
        budget.dispatchDue();
        require(budgetCalls == 1 && budget.stats().overBudgetCallbacks == 1,
                "Slow callback is observed and remaining callbacks yield to another turn");
        budget.dispatchDue();
        require(budgetCalls == 2 && !budget.stats().armed, "Yielded batch finishes without retaining a timer");
        const auto measured = budget.subscribe(
            100,
            [](uint64_t) {
                QThread::msleep(4);
                return true;
            },
            false, "fixture.measured");
        budgetNow += 100;
        budget.dispatchDue();
        const auto timing = budget.registrations().first();
        require(timing.name == "fixture.measured" && timing.deliveries == 1 && timing.executionMicroseconds >= 3000 &&
                    timing.maximumCallbackMicroseconds == timing.executionMicroseconds &&
                    timing.overBudgetCallbacks == 1,
                "Bounded per-registration counters identify slow callbacks without per-frame allocation");
        budget.cancel(measured);
        QObject local;
        std::unique_ptr<cybertasks::PeriodicTask> self;
        self = std::make_unique<cybertasks::PeriodicTask>(local, 5, "fixture.self-cancel", [&] {
            self.reset();
        });
        self->start();
        settle(30);
        require(!self && !scheduler.stats().armed && scheduler.stats().subscriptions == 0,
                "Destroying subscription in its callback is safe");
        cybertasks::PeriodicTimer timer;
        timer.setObjectName("fixture.adapter");
        timer.setSingleShot(true);
        int ticks = 0;
        QObject::connect(&timer, &cybertasks::PeriodicTimer::timeout, &timer, [&] {
            ++ticks;
            if (ticks == 1) {
                timer.start(10);
            }
        });
        timer.start(0);
        settle(60);
        require(ticks == 2 && !timer.isActive(), "Single-shot callback may safely restart the shared timer adapter");
        timer.start(std::numeric_limits<int>::max());
        settle(10);
        require(ticks == 2 && timer.isActive() &&
                    scheduler.registrations().last().interval == uint32_t(std::numeric_limits<int>::max()),
                "Long service deadlines retain QTimer's range without firing early");
        require(timer.remainingTime() > std::numeric_limits<int>::max() - 1000,
                "Deadline inspection retains long pending intervals");
        timer.stop();
        require(timer.remainingTime() == -1, "Paused deadline inspection reports inactive state");
        require(!scheduler.stats().armed, "Stopped adapters do not wake the event loop");
        std::cout
            << "Periodic scheduler: idle, pause, owner lifetime, missed periods, failure and self-cancel passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
