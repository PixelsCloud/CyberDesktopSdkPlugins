#include "libraries/task-runtime/Diagnostics.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <algorithm>

#include "libraries/task-runtime/PeriodicScheduler.h"
#include "libraries/task-runtime/Runtime.h"

namespace cybertasks {
namespace {
QJsonObject poolReport(Runtime& runtime, Domain domain) {
    const auto stats = runtime.stats(domain);
    QJsonArray tasks;
    for (const auto& task : runtime.tasks(domain)) {
        tasks.append(QJsonObject{{"name", task.name},
                                 {"serialKey", task.serialKey},
                                 {"running", task.running},
                                 {"priority", int(task.priority)}});
    }
    return {{"accepted", qint64(stats.accepted)},
            {"rejected", qint64(stats.rejected)},
            {"completed", qint64(stats.completed)},
            {"outstanding", stats.outstanding},
            {"running", stats.running},
            {"peakRunning", stats.peakRunning},
            {"peakOutstanding", qint64(stats.peakOutstanding)},
            {"replaced", qint64(stats.replaced)},
            {"stopFailures", qint64(stats.stopFailures)},
            {"queueMicroseconds", qint64(stats.queueMicroseconds)},
            {"executionMicroseconds", qint64(stats.executionMicroseconds)},
            {"tasks", tasks}};
}

void writeReport(const QString& directory, const QString& suffix = {}) {
    auto& runtime = applicationRuntime();
    QJsonArray groups;
    for (auto* child : QCoreApplication::instance()->children()) {
        auto* scheduler = dynamic_cast<PeriodicScheduler*>(child);
        if (!scheduler) {
            continue;
        }
        const auto stats = scheduler->stats();
        QJsonArray registrations;
        for (const auto& registration : scheduler->registrations()) {
            registrations.append(
                QJsonObject{{"name", registration.name},
                            {"intervalMs", qint64(registration.interval)},
                            {"paused", registration.paused},
                            {"deliveries", qint64(registration.deliveries)},
                            {"executionMicroseconds", qint64(registration.executionMicroseconds)},
                            {"maximumCallbackMicroseconds", qint64(registration.maximumCallbackMicroseconds)},
                            {"overBudgetCallbacks", qint64(registration.overBudgetCallbacks)}});
        }
        groups.append(QJsonObject{{"name", scheduler->objectName()},
                                  {"active", qint64(stats.active)},
                                  {"wakes", qint64(stats.wakes)},
                                  {"deliveries", qint64(stats.deliveries)},
                                  {"failures", qint64(stats.failures)},
                                  {"maximumCallbackMicroseconds", qint64(stats.maximumCallbackMicroseconds)},
                                  {"overBudgetCallbacks", qint64(stats.overBudgetCallbacks)},
                                  {"registrations", registrations}});
    }
    if (!QDir().mkpath(directory)) {
        qWarning() << "Cannot create task diagnostic directory" << directory;
        return;
    }
    const auto path = QDir(directory).filePath(QCoreApplication::applicationName() + suffix + ".json");
    QSaveFile file(path);
    const QJsonObject report{{"utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                             {"application", QCoreApplication::applicationName()},
                             {"pid", QCoreApplication::applicationPid()},
                             {"version", QCoreApplication::applicationVersion()},
                             {"cpu", poolReport(runtime, Domain::Cpu)},
                             {"io", poolReport(runtime, Domain::Io)},
                             {"network", poolReport(runtime, Domain::Network)},
                             {"periodic", groups},
                             {"measurement", "CPU-side task wall time and UI callback duration; not GPU utilization"}};
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson()) < 0 || !file.commit()) {
        qWarning() << "Cannot write task diagnostic report" << path << file.errorString();
    }
}
}  // namespace

void scheduleDiagnosticReport(QObject& owner) {
    const auto directory = qEnvironmentVariable("CYBER_TASK_REPORT_DIR");
    if (directory.isEmpty() || !QDir::isAbsolutePath(directory)) {
        return;
    }
    bool valid = false;
    const int requested = qEnvironmentVariableIntValue("CYBER_TASK_REPORT_DELAY_MS", &valid);
    const int delay = valid ? std::clamp(requested, 1000, 300000) : 60000;
    const int warmup = std::clamp(qEnvironmentVariableIntValue("CYBER_TASK_REPORT_WARMUP_MS"), 0, 300000);
    if (warmup) {
        QTimer::singleShot(warmup, &owner, [directory] {
            writeReport(directory, ".baseline");
        });
    }
    QTimer::singleShot(warmup + delay, &owner, [directory] {
        writeReport(directory);
    });
}
}  // namespace cybertasks
