#pragma once

#include <QObject>
#include <memory>

namespace cybertasks {
class PeriodicTask;

// QObject adapter for existing UI signals. It has no private QTimer.
// Temporary delays and native/media clocks must continue using their own APIs.
class PeriodicTimer final : public QObject {
    Q_OBJECT
public:
    explicit PeriodicTimer(QObject* parent = nullptr);
    ~PeriodicTimer() override;
    void setInterval(int milliseconds);
    void setSingleShot(bool singleShot);
    void start();
    void start(int milliseconds);
    void stop();
    bool isActive() const;
    int interval() const;
    int remainingTime() const;

signals:
    void timeout();

private:
    std::unique_ptr<PeriodicTask> task_;
    int interval_ = 16;
    bool singleShot_ = false;
};
}  // namespace cybertasks
