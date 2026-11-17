#pragma once
#include <QFuture>
#include <type_traits>
#include <utility>

#include "libraries/task-runtime/Runtime.h"

namespace cybertasks {
// For existing result-based APIs: overload is an explicit failure result, never
// execution of the task on the UI thread. Failure must only construct a cheap
// value identifying failure (not a successful/default business result).
template <class Failure, class Function>
auto runOr(Domain domain, QString name, Failure failure, Function function,
           TaskOptions options = {.priority = Priority::Interactive}) -> QFuture<std::invoke_result_t<Function>> {
    using Result = std::invoke_result_t<Function>;
    static_assert(std::is_same_v<Result, std::invoke_result_t<Failure>>);
    auto future = applicationRuntime().submit(domain, std::move(name), std::move(function), std::move(options));
    if (future) {
        return *future;
    }
    if constexpr (std::is_void_v<Result>) {
        failure();
        return QtFuture::makeReadyVoidFuture();
    } else {
        return QtFuture::makeReadyValueFuture(failure());
    }
}

template <class Failure, class Function>
auto runSerialOr(Domain domain, QString name, QString serialKey, Failure failure, Function function)
    -> QFuture<std::invoke_result_t<Function>> {
    TaskOptions options;
    options.priority = Priority::Interactive;
    options.serialKey = std::move(serialKey);
    return runOr(domain, std::move(name), std::move(failure), std::move(function), std::move(options));
}
}  // namespace cybertasks
