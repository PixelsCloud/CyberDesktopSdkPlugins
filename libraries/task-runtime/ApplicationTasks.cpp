#include "libraries/task-runtime/ApplicationTasks.h"

#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <QTimer>

#include "libraries/task-runtime/Diagnostics.h"
#include "libraries/task-runtime/Runtime.h"

namespace cybertasks {
struct ApplicationTasks::Impl final : QObject {
    Runtime& runtime;
    QTimer poll;

    Impl() : runtime(applicationRuntime()) {
        QCoreApplication::instance()->installEventFilter(this);
        scheduleDiagnosticReport(*this);
        poll.setSingleShot(true);
        poll.setInterval(20);
        QObject::connect(&poll, &QTimer::timeout, this, [this] {
            if (runtime.idle()) {
                QCoreApplication::quit();
            } else {
                poll.start();
            }
        });
    }

    ~Impl() override {
        QCoreApplication::instance()->removeEventFilter(this);
        runtime.drain();
    }

    bool eventFilter(QObject* object, QEvent* event) override {
        if (object == QCoreApplication::instance() && event->type() == QEvent::Quit) {
            // Qt may veto Quit in a window close handler. Do not permanently
            // close admissions until aboutToQuit confirms that approval.
            if (!runtime.idle()) {
                poll.start();
                event->ignore();
                return true;
            }
        }
        return QObject::eventFilter(object, event);
    }
};

ApplicationTasks::ApplicationTasks() : impl_(std::make_unique<Impl>()) {}

ApplicationTasks::~ApplicationTasks() = default;
}  // namespace cybertasks
