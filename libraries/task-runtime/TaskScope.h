#pragma once

#include <memory>

namespace cybertasks {
struct CancellationState;

class Cancellation final {
public:
    Cancellation();
    bool canceled() const;

private:
    friend class TaskScope;
    explicit Cancellation(std::shared_ptr<CancellationState> state);
    std::shared_ptr<CancellationState> state_;
};

// UI owner holds the scope; tasks retain tokens, never the owner itself.
class TaskScope final {
public:
    TaskScope();
    ~TaskScope();
    TaskScope(const TaskScope&) = delete;
    TaskScope& operator=(const TaskScope&) = delete;
    Cancellation token() const;
    void cancel();
    void renew();

private:
    std::shared_ptr<CancellationState> state_;
};
}  // namespace cybertasks
