#include "geometry_filter_probe.hpp"
#include "worker_policy.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>

using namespace hyperion::gta;
using namespace std::chrono_literals;

constexpr bool worker_hysteresis() {
    AdaptiveWorkerBudget budget(1, 2);
    if (budget.choose(true, 1280, 3ms) != 1 || budget.choose(true, 1280, 4ms) != 1 ||
        budget.choose(true, 1792, 0ms) != 2) {
        return false;
    }
    if (budget.choose(true, 128, 0ms) != 1 || budget.choose(true, 1024, 0ms) != 2 ||
        budget.choose(true, 1024, 0ms) != 1 || budget.choose(true, 3072, 0ms) != 2) {
        return false;
    }
    AdaptiveWorkerBudget fixed(2, 2);
    AdaptiveWorkerBudget clamped(2, 1);
    return fixed.choose(true, 8, 0ms) == 2 && clamped.choose(true, 8192, 8ms) == 1 &&
        budget.choose(false, 1, 0ms) == 2;
}
static_assert(worker_hysteresis());
static_assert(busy_percent({0, 0, 0}, {25, 80, 20}) == 75);
static_assert(busy_percent({10, 100, 30}, {9, 100, 31}) == -1);
static_assert(busy_percent({0, 0, 0}, {1, 0, 5}) == -1);
static_assert(collision_cache_bytes(0) == 1024u * 1024u);
static_assert(collision_cache_bytes(UINT32_MAX) == 16384u * 1024u);
static_assert(fits_collision_cache(1023, 1, 1024) && !fits_collision_cache(1024, 1, 1024));
static_assert(!fits_collision_cache(UINT32_MAX, UINT32_MAX, 1024));

constexpr bool resource_backoff() {
    CpuPressureWindow cpu;
    AdaptiveWorkerBudget elastic(1, 2);
    AdaptiveWorkerBudget fixed(2, 2);
    return !cpu.observe(90) && cpu.observe(95) && cpu.observe(78) &&
        elastic.choose(true, 8192, 8ms, true) == 1 &&
        fixed.choose(true, 8192, 8ms, true) == 0 &&
        fixed.choose(false, 8192, 8ms, true) == 2 &&
        cpu.observe(75) && !cpu.observe(70) && !cpu.observe(-1);
}
static_assert(resource_backoff());

constexpr bool experimental_third_worker() {
    AdaptiveWorkerBudget default_pool(1, 2);
    AdaptiveWorkerBudget opt_in(1, 3);
    AdaptiveWorkerBudget fixed(2, 3);
    return default_pool.choose(true, 4096, 1ms, false, true) == 2 &&
        opt_in.choose(true, 3071, 1ms, false, true) == 1 &&
        opt_in.choose(true, 3072, 1ms, false, false) == 2 &&
        opt_in.choose(true, 3072, 4ms, false, true) == 2 &&
        opt_in.choose(true, 3072, 3ms, false, true) == 3 &&
        opt_in.choose(true, 4096, 1ms, true, true) == 1 &&
        opt_in.choose(false, 4096, 1ms, false, true) == 2 &&
        fixed.choose(true, 4096, 1ms, true, true) == 0 &&
        fixed.choose(true, 4096, 1ms, false, true) == 3;
}
static_assert(experimental_third_worker());

constexpr QuantizedBounds origin{{0, 0, 0}, {0, 0, 0}};
static_assert(may_hit_quantized_box({-32768, -32768, 0}, {32767, 32767, 0}, origin));
static_assert(!may_hit_quantized_box({-32768, -32768, 1}, {32767, 32767, 1}, origin));
static_assert(may_hit_quantized_box({0, 0, 0}, {0, 0, 0}, origin));
static_assert(may_hit_quantized_box({2, 2, 2}, {2, 2, 2}, {{0, 0, 1}, {0, 0, -1}}));

bool reference(const QuantizedPoint& a, const QuantizedPoint& b, const QuantizedBounds& box) {
    double first = 0, last = 1;
    for (std::size_t axis = 0; axis < a.size(); ++axis) {
        const double delta = b[axis] - a[axis];
        if (delta == 0) {
            if (a[axis] < box.lower[axis] || a[axis] > box.upper[axis]) {
                return false;
            }
            continue;
        }
        auto near = (box.lower[axis] - a[axis]) / delta;
        auto far = (box.upper[axis] - a[axis]) / delta;
        if (near > far) {
            std::swap(near, far);
        }
        first = std::max(first, near);
        last = std::min(last, far);
    }
    return first <= last;
}

int main() {
    constexpr unsigned cases = 1000000;
    std::mt19937 random(87139);
    auto point = [&random] {
        std::uniform_int_distribution<int> sample(-32768, 32767);
        return QuantizedPoint{static_cast<std::int16_t>(sample(random)),
            static_cast<std::int16_t>(sample(random)), static_cast<std::int16_t>(sample(random))};
    };
    for (unsigned n = 0; n < cases; ++n) {
        const auto a = point();
        const auto b = point();
        const auto left = point();
        const auto right = point();
        QuantizedBounds box;
        for (std::size_t axis = 0; axis < a.size(); ++axis) {
            box.lower[axis] = std::min(left[axis], right[axis]);
            box.upper[axis] = std::max(left[axis], right[axis]);
        }
        const auto expected = reference(a, b, box);
        if (may_hit_quantized_box(a, b, box) != expected || may_hit_quantized_box(b, a, box) != expected) {
            std::fprintf(stderr, "Geometry case %u differs from reference.\n", n);
            return 1;
        }
    }
    std::printf("Worker hysteresis assertions and %u bidirectional geometry cases passed.\n", cases);
}

