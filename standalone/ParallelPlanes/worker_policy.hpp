#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace hyperion::gta {

inline constexpr unsigned automatic_collision_worker_limit = 2;
inline constexpr unsigned maximum_collision_workers = 3;

constexpr unsigned collision_workers(unsigned requested, std::size_t physical_cores,
    unsigned available_logical, bool allow_experimental = false) noexcept {
    const auto preferred = requested ? requested : physical_cores >= 4 ? automatic_collision_worker_limit : 1u;
    auto proven_capacity = physical_cores >= 2 && available_logical >= 2 ? automatic_collision_worker_limit : 1u;
    // Keep at least half the eligible physical cores outside the speculative worker budget.
    if (allow_experimental && requested == maximum_collision_workers && physical_cores >= 6 && available_logical >= 6) {
        proven_capacity = maximum_collision_workers;
    }
    return std::clamp(preferred, 1u, proven_capacity);
}

class AdaptiveWorkerBudget {
public:
    constexpr AdaptiveWorkerBudget(unsigned minimum, unsigned maximum) noexcept
        : maximum_(std::clamp(maximum, 1u, maximum_collision_workers)),
          standard_maximum_(std::min(maximum_, automatic_collision_worker_limit)),
          minimum_(std::clamp(minimum, 1u, standard_maximum_)),
          current_(minimum_) {}

    constexpr unsigned choose(bool adaptive, std::size_t triangles,
        std::chrono::steady_clock::duration queue_age, bool contended = false, bool third_worker_allowed = false) noexcept {
        if (adaptive && contended) {
            // Skip speculation rather than violating the selected minimum.
            current_ = minimum_;
            heavy_streak_ = light_streak_ = 0;
            return minimum_ == 1 ? 1u : 0u;
        }
        if (!adaptive) {
            return standard_maximum_;
        }

        const bool pressured = queue_age >= std::chrono::milliseconds(4);
        if (third_worker_allowed && maximum_ > standard_maximum_ && !pressured && triangles >= 3072) {
            current_ = standard_maximum_;
            heavy_streak_ = 2;
            light_streak_ = 0;
            return maximum_;
        }
        if (minimum_ == standard_maximum_) {
            return standard_maximum_;
        }

        const bool substantial = triangles >= 1792 || (triangles >= 1280 && pressured);
        const bool light = triangles <= 1024 && !pressured;
        heavy_streak_ = substantial ? std::min(heavy_streak_ + 1, 2u) : 0;
        light_streak_ = light ? std::min(light_streak_ + 1, 3u) : 0;
        if (triangles >= 3072 || heavy_streak_ == 2) {
            current_ = standard_maximum_;
        } else if (light_streak_ == 3) {
            current_ = minimum_;
        }

        // Splitting a tiny batch cannot usefully pay the second dispatch cost.
        return triangles < 512 ? minimum_ : current_;
    }

private:
    unsigned maximum_;
    unsigned standard_maximum_;
    unsigned minimum_;
    unsigned current_;
    unsigned heavy_streak_ = 0;
    unsigned light_streak_ = 0;
};

constexpr unsigned collision_cache_bytes(unsigned maximum_kib) noexcept {
    return std::clamp(maximum_kib, 1024u, 16384u) * 1024u;
}

constexpr bool fits_collision_cache(unsigned used, unsigned added, unsigned budget) noexcept {
    return used <= budget && added <= budget - used;
}

struct CpuTicks { std::uint64_t idle, kernel, user; };

constexpr int busy_percent(CpuTicks previous, CpuTicks current) noexcept {
    if (current.idle < previous.idle || current.kernel < previous.kernel || current.user < previous.user) {
        return -1;
    }
    const auto idle = current.idle - previous.idle;
    const auto kernel = current.kernel - previous.kernel;
    const auto user = current.user - previous.user;
    if (idle > kernel || user > UINT64_MAX - kernel || kernel + user == 0) {
        return -1;
    }
    return static_cast<int>(100.0 * static_cast<double>(kernel + user - idle) /
        static_cast<double>(kernel + user));
}

class CpuPressureWindow {
public:
    constexpr bool observe(int percent) noexcept {
        if (percent < 0) {
            crowded_ = false;
        }
        high_ = percent >= 90 ? std::min(high_ + 1, 2u) : 0;
        low_ = percent >= 0 && percent <= 75 ? std::min(low_ + 1, 2u) : 0;
        if (high_ == 2) {
            crowded_ = true;
        } else if (low_ == 2) {
            crowded_ = false;
        }
        return crowded_;
    }
private:
    unsigned high_ = 0;
    unsigned low_ = 0;
    bool crowded_ = false;
};

constexpr bool expired_collision_batch(bool adaptive, std::chrono::steady_clock::duration age) noexcept {
    return adaptive && age >= std::chrono::milliseconds(75);
}

static_assert(collision_workers(0, 0, 0) == 1);
static_assert(collision_workers(0, 2, 4) == 1);
static_assert(collision_workers(0, 8, 16) == 2);
static_assert(collision_workers(2, 8, 1) == 1);
static_assert(collision_workers(2, 1, 2) == 1);
static_assert(collision_workers(2, 0, 0) == 1);
static_assert(collision_workers(2, 2, 2) == 2);
static_assert(collision_workers(1, 8, 16) == 1);
static_assert(collision_workers(0, 16, 32, true) == 2);
static_assert(collision_workers(3, 16, 32) == 2);
static_assert(collision_workers(3, 5, 10, true) == 2);
static_assert(collision_workers(3, 6, 6, true) == 3);
static_assert(collision_workers(4, 16, 32, true) == 2);
static_assert(!expired_collision_batch(true, std::chrono::milliseconds(74)));
static_assert(expired_collision_batch(true, std::chrono::milliseconds(75)));
static_assert(!expired_collision_batch(false, std::chrono::seconds(1)));

}
