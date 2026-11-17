#include <QCoreApplication>
#include <QSemaphore>
#include <QThread>
#include <atomic>
#include <iostream>
#include <stdexcept>

#include "libraries/task-runtime/Runtime.h"

namespace {
void require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QSemaphore entered, release;
        std::atomic_int canceledCalls = 0;
        cybertasks::Runtime runtime({1, 1, 2, 100});
        const auto mainThread = QThread::currentThreadId();
        auto first = runtime.submit(cybertasks::Domain::Cpu, "blocked", [&] {
            entered.release();
            // Bounded fixture wait even if an assertion fails.
            release.tryAcquire(1, 3000);
            return QThread::currentThreadId() != mainThread;
        });
        require(first.has_value() && entered.tryAcquire(1, 3000), "Worker starts off the UI thread");
        auto canceled = runtime.submit(cybertasks::Domain::Cpu, "canceled", [&] {
            ++canceledCalls;
        });
        require(canceled.has_value(), "Second task queues");
        canceled->cancel();
        const bool rejected = !runtime.submit(cybertasks::Domain::Cpu, "overflow", [] {
            return 0;
        });
        auto io = runtime.submit(cybertasks::Domain::Io, "independent-io", [] {
            return 42;
        });
        require(io.has_value() && io->result() == 42, "IO continues while CPU pool is busy");
        release.release();
        require(first->result(), "No caller-runs fallback");
        canceled->waitForFinished();
        require(rejected && canceledCalls == 0, "Capacity and queued cancellation are enforced");
        auto failed = runtime.submit(cybertasks::Domain::Io, "failure", []() -> int {
            throw std::runtime_error("expected");
        });
        require(failed.has_value(), "Exception task admitted");
        bool propagated = false;
        try {
            (void)failed->result();
        } catch (...) {
            propagated = true;
        }
        require(propagated, "Exceptions settle their future");
        runtime.drain();
        const auto stats = runtime.stats(cybertasks::Domain::Cpu);
        require(stats.outstanding == 0 && stats.running == 0 && stats.completed == 2 && stats.peakRunning == 1 &&
                    stats.peakOutstanding == 2 && stats.rejected == 1,
                "Accounting drains and concurrency remains bounded");
        require(!runtime.submit(cybertasks::Domain::Cpu, "after-stop",
                                [] {
                                }),
                "Shutdown rejects new work");
        std::cout << "Task runtime: bounded concurrency, overload, cancellation, IO isolation, exceptions and shutdown "
                     "passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
