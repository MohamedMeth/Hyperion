#include <hyperion/scheduler.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace hyperion {
namespace {

using Clock = std::chrono::steady_clock;

struct Batch {
    explicit Batch(std::span<const Task> input)
        : tasks(input), remaining_parents(input.size()), dependents(input.size()) {
        ready.reserve(input.size());
        for (std::size_t id = 0; id < tasks.size(); ++id) {
            const Task& task = tasks[id];
            if (!task.execute) {
                throw std::invalid_argument("task has no callback");
            }
            auto parents = task.dependencies;
            std::sort(parents.begin(), parents.end());
            if (std::adjacent_find(parents.begin(), parents.end()) != parents.end()) {
                throw std::invalid_argument("duplicate task dependency");
            }
            remaining_parents[id] = parents.size();
            for (const auto parent : parents) {
                if (parent >= tasks.size()) {
                    throw std::invalid_argument("task dependency is outside the graph");
                }
                dependents[parent].push_back(id);
            }
            if (parents.empty()) {
                ready.push_back(id);
            }
        }

        auto counts = remaining_parents;
        auto order = ready;
        order.reserve(tasks.size());
        for (std::size_t head = 0; head < order.size(); ++head) {
            for (const auto child : dependents[order[head]]) {
                if (--counts[child] == 0) {
                    order.push_back(child);
                }
            }
        }
        if (order.size() != tasks.size()) {
            throw std::invalid_argument("task dependencies contain a cycle");
        }
    }

    void stop(Outcome outcome) {
        if (!stopped && report.finished < tasks.size()) {
            stopped = true;
            report.outcome = outcome;
        }
    }

    std::span<const Task> tasks;
    std::vector<std::size_t> remaining_parents;
    std::vector<std::vector<std::size_t>> dependents;
    std::vector<std::size_t> ready;
    std::size_t head = 0;
    std::size_t in_flight = 0;
    Clock::time_point deadline = Clock::time_point::max();
    std::stop_source stop_source;
    bool stopped = false;
    RunReport report;
};

}

struct Scheduler::State {
    explicit State(std::size_t worker_count) {
        if (worker_count == 0) {
            throw std::invalid_argument("worker count must be positive");
        }
        workers.reserve(worker_count);
        for (std::size_t i = 0; i < worker_count; ++i) {
            workers.emplace_back([this](std::stop_token stop) { worker_loop(stop); });
        }
    }

    void worker_loop(std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (changed.wait(lock, stop, [this] {
            return active && !active->stopped && active->head < active->ready.size();
        })) {
            Batch& batch = *active;
            if (Clock::now() >= batch.deadline) {
                batch.stop(Outcome::timed_out);
                changed.notify_all();
                continue;
            }
            const auto id = batch.ready[batch.head++];
            ++batch.report.started;
            ++batch.in_flight;
            batch.report.maximum_concurrency =
                std::max(batch.report.maximum_concurrency, batch.in_flight);
            lock.unlock();

            std::exception_ptr failure;
            try {
                batch.tasks[id].execute(batch.stop_source.get_token());
            } catch (...) {
                failure = std::current_exception();
            }

            lock.lock();
            if (failure && !batch.report.first_failure) {
                batch.report.first_failure = failure;
                batch.stop(Outcome::task_failed);
            }
            if (Clock::now() >= batch.deadline) {
                batch.stop(Outcome::timed_out);
            }
            ++batch.report.finished;
            --batch.in_flight;
            if (!batch.stopped) {
                for (const auto child : batch.dependents[id]) {
                    if (--batch.remaining_parents[child] == 0) {
                        batch.ready.push_back(child);
                    }
                }
            }
            changed.notify_all();
        }
    }

    std::atomic<bool> running = false;
    std::mutex mutex;
    std::condition_variable_any changed;
    Batch* active = nullptr;
    std::vector<std::jthread> workers;
};

Scheduler::Scheduler(std::size_t worker_count) : state_(std::make_unique<State>(worker_count)) {}
Scheduler::~Scheduler() = default;

RunReport Scheduler::run(
    std::span<const Task> tasks,
    std::stop_token cancellation,
    std::optional<Clock::duration> timeout) {
    State& state = *state_;
    if (state.running.exchange(true)) {
        throw std::logic_error("scheduler already has an active run");
    }
    struct ReleaseRun {
        std::atomic<bool>& running;
        ~ReleaseRun() { running.store(false); }
    } release{state.running};

    Batch batch(tasks);
    const auto start = Clock::now();
    if (timeout) {
        const auto duration = std::max(*timeout, Clock::duration::zero());
        if (start <= batch.deadline - duration) {
            batch.deadline = start + duration;
        }
    }

    std::stop_callback cancel(cancellation, [&] {
        std::lock_guard lock(state.mutex);
        batch.stop(Outcome::cancelled);
        state.changed.notify_all();
    });

    std::unique_lock lock(state.mutex);
    if (Clock::now() >= batch.deadline) {
        batch.stop(Outcome::timed_out);
    }
    state.active = &batch;
    state.changed.notify_all();
    const auto finished = [&] {
        return batch.stopped || batch.report.finished == tasks.size();
    };
    if (batch.deadline == Clock::time_point::max()) {
        state.changed.wait(lock, finished);
    } else if (!state.changed.wait_until(lock, batch.deadline, finished)) {
        batch.stop(Outcome::timed_out);
    }

    if (batch.stopped) {
        // Requesting stop may invoke callbacks registered by task code.
        lock.unlock();
        batch.stop_source.request_stop();
        lock.lock();
        state.changed.wait(lock, [&] { return batch.in_flight == 0; });
    }

    state.active = nullptr;
    batch.report.elapsed = Clock::now() - start;
    return batch.report;
}

}
