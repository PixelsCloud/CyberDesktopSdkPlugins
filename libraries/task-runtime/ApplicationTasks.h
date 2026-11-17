#pragma once

#include <memory>

namespace cybertasks {
// Construct after QApplication and before windows. Normal Quit waits for owned
// tasks with an active event loop. Direct exit paths still drain before Qt dies.
class ApplicationTasks final {
public:
    ApplicationTasks();
    ~ApplicationTasks();
    ApplicationTasks(const ApplicationTasks&) = delete;
    ApplicationTasks& operator=(const ApplicationTasks&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cybertasks
