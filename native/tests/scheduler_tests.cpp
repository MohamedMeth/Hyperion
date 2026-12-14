#include <hyperion/scheduler.hpp>
#ifdef _WIN32
#include <hyperion/cpu_topology.hpp>
#endif

#include <array>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <latch>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

using hyperion::Outcome;
using hyperion::Scheduler;
using hyperion::Task;
using namespace std::chrono_literals;

void require(bool passes, const char* message) {
    if (!passes) {
        throw std::runtime_error(message);
    }
}

void parallel_dependencies() {
    Scheduler scheduler(2);
    std::latch both_running(2);
    std::array<int, 2> inputs{};
    int result = 0;

    const std::array<Task, 3> tasks{{
        {{}, [&](auto) { both_running.arrive_and_wait(); inputs[0] = 20; }},
        {{}, [&](auto) { both_running.arrive_and_wait(); inputs[1] = 22; }},
        {{0, 1}, [&](auto) { result = inputs[0] + inputs[1]; }}
    }};

    const auto report = scheduler.run(tasks);
    require(report.outcome == Outcome::complete, "valid graph failed");
    require(report.started == 3 && report.finished == 3, "expected three complete tasks");
    require(report.maximum_concurrency == 2, "tasks did not overlap on two workers");
    require(result == 42, "join did not observe both parent results");
}

void wait_for_stop(std::stop_token stop) {
    std::mutex mutex;
    std::condition_variable_any changed;
    std::unique_lock lock(mutex);
    changed.wait(lock, stop, [] { return false; });
}

void cancellation_and_reuse() {
    Scheduler scheduler(1);
    std::latch started(1);
    std::stop_source cancellation;
    bool drained = false;
    bool successor_ran = false;

    const std::array<Task, 2> tasks{{
        {{}, [&](auto stop) { started.count_down(); wait_for_stop(stop); drained = true; }},
        {{0}, [&](auto) { successor_ran = true; }}
    }};

    const auto skipped = scheduler.run(tasks, {}, 0ms);
    require(skipped.outcome == Outcome::timed_out && skipped.started == 0,
        "immediate timeout must prevent dispatch");

    std::jthread cancel_after_start([&] { started.wait(); cancellation.request_stop(); });
    const auto cancelled = scheduler.run(tasks, cancellation.get_token());
    require(cancelled.outcome == Outcome::cancelled && cancelled.finished == 1,
        "cancellation must drain started tasks");
    require(drained && !successor_ran, "cancelled graph dispatched a successor");

    const auto already_cancelled = scheduler.run(tasks, cancellation.get_token());
    require(already_cancelled.outcome == Outcome::cancelled && already_cancelled.started == 0,
        "pre-cancelled graph dispatched a callback");

    const std::array<Task, 1> independent{{{{}, [](auto) {}}}};
    require(scheduler.run(independent).outcome == Outcome::complete,
        "scheduler could not be reused after cancellation");
}

void running_timeout() {
    Scheduler scheduler(1);
    const std::array<Task, 2> tasks{{
        {{}, [](auto stop) { wait_for_stop(stop); }},
        {{0}, [](auto) { throw std::logic_error("timeout dispatched a successor"); }}
    }};
    const auto report = scheduler.run(tasks, {}, 25ms);
    require(report.outcome == Outcome::timed_out, "deadline did not stop batch");
    require(report.started == report.finished && report.started <= 1,
        "timeout returned before drain or dispatched a successor");
    require(!report.first_failure, "successor executed after timeout");
}

void task_failure_and_reentry() {
    Scheduler scheduler(1);
    const std::array<Task, 2> tasks{{
        {{}, [&](auto) {
            try {
                (void)scheduler.run({});
            } catch (const std::logic_error&) {
                throw std::runtime_error("worker failure");
            }
        }},
        {{0}, [](auto) { throw std::logic_error("failed parent released successor"); }}
    }};

    const auto report = scheduler.run(tasks);
    require(report.outcome == Outcome::task_failed && report.started == 1,
        "throwing task must stop its dependents");
    require(report.first_failure != nullptr, "first failure was not retained");
    try {
        std::rethrow_exception(report.first_failure);
    } catch (const std::runtime_error& error) {
        require(std::string_view(error.what()) == "worker failure", "wrong task failure");
    }
    require(scheduler.run({}).outcome == Outcome::complete,
        "scheduler could not be reused after task failure");
}

void rejects_invalid_graphs() {
    Scheduler scheduler(1);
    const auto execute = [](auto) { throw std::runtime_error("invalid task was dispatched"); };
    const std::array<std::array<Task, 2>, 4> invalid{{
        {{{{1}, execute}, {{0}, execute}}},
        {{{{}, execute}, {{0, 0}, execute}}},
        {{{{}, execute}, {{2}, execute}}},
        {{{{}, {}}, {{}, execute}}}
    }};

    for (const auto& tasks : invalid) {
        try {
            (void)scheduler.run(tasks);
        } catch (const std::invalid_argument&) {
            continue;
        }
        throw std::runtime_error("invalid graph was accepted");
    }
}

}

int main() {
    try {
        parallel_dependencies();
        rejects_invalid_graphs();
        cancellation_and_reuse();
        running_timeout();
        task_failure_and_reentry();
#ifdef _WIN32
        const auto topology = hyperion::query_cpu_topology();
        require(topology.physical_cores > 0, "Windows reported no physical cores");
        require(topology.logical_processors.size() >= topology.physical_cores,
            "Windows reported fewer logical processors than physical cores");
        std::cout << "Windows CPU topology: " << topology.physical_cores << " physical, "
                  << topology.logical_processors.size() << " logical, heterogeneous="
                  << std::boolalpha << topology.heterogeneous << '\n';
#endif
        std::cout << "Scheduler checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
