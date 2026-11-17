#include "libraries/task-runtime/TaskScope.h"

#include <atomic>
#include <utility>

namespace cybertasks {
struct CancellationState {
    std::atomic_bool canceled{false};
};

Cancellation::Cancellation() = default;

Cancellation::Cancellation(std::shared_ptr<CancellationState> state) : state_(std::move(state)) {}

bool Cancellation::canceled() const {
    return state_ && state_->canceled.load(std::memory_order_relaxed);
}

TaskScope::TaskScope() : state_(std::make_shared<CancellationState>()) {}

TaskScope::~TaskScope() {
    cancel();
}

Cancellation TaskScope::token() const {
    return Cancellation(state_);
}

void TaskScope::cancel() {
    state_->canceled.store(true, std::memory_order_relaxed);
}

void TaskScope::renew() {
    auto next = std::make_shared<CancellationState>();
    cancel();
    state_ = std::move(next);
}
}  // namespace cybertasks
