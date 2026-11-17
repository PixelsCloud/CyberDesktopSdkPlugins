#include <QCoreApplication>
#include <QEvent>
#include <QSemaphore>
#include <QTimer>
#include <iostream>

#include "libraries/task-runtime/ApplicationTasks.h"
#include "libraries/task-runtime/Runtime.h"

namespace {
class VetoOnce final : public QObject {
public:
    bool enabled = false;
    int vetoes = 0;

    bool eventFilter(QObject*, QEvent* event) override {
        if (enabled && event->type() == QEvent::Quit) {
            enabled = false;
            ++vetoes;
            event->ignore();
            return true;
        }
        return false;
    }
};
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QSemaphore entered, release;
    VetoOnce veto;
    const bool testVeto = app.arguments().contains("--veto");
    veto.enabled = testVeto;
    app.installEventFilter(&veto);
    cybertasks::ApplicationTasks lifetime;
    auto& runtime = cybertasks::applicationRuntime();
    auto work = runtime.submit(cybertasks::Domain::Io, "shutdown.running", [&] {
        entered.release();
        return release.tryAcquire(1, 3000);
    });
    if (!work || !entered.tryAcquire(1, 3000)) {
        return 1;
    }
    int beats = 0;
    QTimer heartbeat;
    heartbeat.setInterval(5);
    QObject::connect(&heartbeat, &QTimer::timeout, &app, [&] {
        ++beats;
    });
    heartbeat.start();
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    QTimer::singleShot(40, &app, [&] {
        release.release();
    });
    bool acceptedAfterVeto = false;
    if (testVeto) {
        QTimer::singleShot(100, &app, [&] {
            acceptedAfterVeto = veto.vetoes == 1 && runtime
                                                        .submit(cybertasks::Domain::Cpu, "after-veto",
                                                                [] {
                                                                })
                                                        .has_value();
            app.quit();
        });
    }
    QTimer::singleShot(4000, &app, [&] {
        app.exit(2);
    });
    const auto result = app.exec();
    const bool stopped = !runtime
                              .submit(cybertasks::Domain::Cpu, "after-approved-quit",
                                      [] {
                                      })
                              .has_value();
    if (result || !work->result() || !runtime.idle() || beats < 2 || !stopped || (testVeto && !acceptedAfterVeto)) {
        std::cerr << "Shutdown did not drain while keeping UI event loop responsive\n";
        return 1;
    }
    std::cout << "Application shutdown: active event loop drained owned work before exit\n";
    return 0;
}
