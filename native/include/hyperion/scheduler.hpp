#pragma once

#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace hyperion {

struct Task {
    std::vector<std::size_t> dependencies;
    std::function<void(std::stop_token)> execute;
};

enum class Outcome { complete, cancelled, timed_out, task_failed };

struct RunReport {
    Outcome outcome = Outcome::complete;
    std::size_t started = 0;
    std::size_t finished = 0;
    std::size_t maximum_concurrency = 0;
    std::exception_ptr first_failure;
    std::chrono::steady_clock::duration elapsed{};
};

class Scheduler {
public:
    explicit Scheduler(std::size_t worker_count);
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // The task graph and callback captures must stay alive until run returns.
    // A scheduler accepts one batch at a time. Invalid graphs throw std::invalid_argument.
    // Tasks already running when the batch stops are drained before returning.
    [[nodiscard]] RunReport run(
        std::span<const Task> tasks,
        std::stop_token cancellation = {},
        std::optional<std::chrono::steady_clock::duration> timeout = {});

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
