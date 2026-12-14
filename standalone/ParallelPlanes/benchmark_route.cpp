#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "benchmark_route.hpp"
#include <MinHook.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace hyperion::gta {
namespace {
struct Coordinates { float x, y, z; };

constexpr std::uintptr_t update_pads_entry = 0x541dd0;
constexpr std::uintptr_t show_raster_entry = 0x745240;
constexpr std::uintptr_t find_player_entry = 0x56e210;
constexpr std::uintptr_t pad_zero = 0xb73458;
constexpr std::uintptr_t cutscene_running = 0xb5f851;
constexpr std::uintptr_t code_paused = 0xb7cb48;
constexpr std::uintptr_t user_paused = 0xb7cb49;
constexpr std::uintptr_t game_milliseconds = 0xb7cb84;

void (__cdecl* update_pads)() = nullptr;
void* (__cdecl* show_raster)(void*) = nullptr;
HANDLE route_log;
void (*report_metrics)(const char*) = nullptr;

enum class Phase { waiting, intro, settle, stationary, walking, complete };
Phase phase = Phase::waiting;
std::uint32_t began = 0;
std::array<long long, 16384> raster_ticks{};
std::array<long long, 16384> intervals{};
std::size_t raster_count = 0;
std::size_t walking_start = 0;
bool raster_overflow = false;
std::atomic<DWORD> route_owner{0};

template<class T> T& engine(std::uintptr_t address) {
    return *reinterpret_cast<T*>(address);
}

Coordinates position_of(std::uintptr_t ped) {
    if (!ped) {
        return {};
    }
    const auto matrix = engine<std::uintptr_t>(ped + 0x14);
    return engine<Coordinates>(matrix ? matrix + 0x30 : ped + 4);
}

void* __cdecl benchmark_show_raster(void* camera) {
    if (route_owner.load(std::memory_order_acquire) != GetCurrentThreadId() ||
        (phase != Phase::stationary && phase != Phase::walking)) {
        return show_raster(camera);
    }
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);
    auto* result = show_raster(camera);
    if (result) {
        if (raster_count < raster_ticks.size()) {
            raster_ticks[raster_count++] = qpc.QuadPart;
        } else {
            raster_overflow = true;
        }
    }
    return result;
}

void emit_raster_intervals(const char* name, std::size_t first, std::size_t end) {
    if (raster_overflow || end - first <= 1) {
        return;
    }
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency)) {
        return;
    }
    const auto count = end - first - 1;
    for (std::size_t i = 0; i < count; ++i) {
        intervals[i] = raster_ticks[first + i + 1] - raster_ticks[first + i];
    }
    std::sort(intervals.begin(), intervals.begin() + count);
    const double duration = static_cast<double>(raster_ticks[end - 1] - raster_ticks[first]);
    if (duration <= 0) {
        return;
    }
    const double ticks_to_ms = 1000.0 / static_cast<double>(frequency.QuadPart);
    char line[250];
    sprintf_s(line, "bench_raster phase=%s intervals=%zu fps=%.3f p95_ms=%.4f p99_ms=%.4f duration_ms=%.3f\n",
        name, count, static_cast<double>(count) * static_cast<double>(frequency.QuadPart) / duration,
        static_cast<double>(intervals[(count * 95 + 99) / 100 - 1]) * ticks_to_ms,
        static_cast<double>(intervals[(count * 99 + 99) / 100 - 1]) * ticks_to_ms,
        duration * ticks_to_ms);
    log_line(route_log, line);
}

void emit(const char* name, std::uintptr_t ped) {
    const auto position = position_of(ped);
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);
    char line[240];
    sprintf_s(line, "bench phase=%s qpc=%lld sim_ms=%u x=%.2f y=%.2f z=%.2f\n",
        name, qpc.QuadPart, engine<std::uint32_t>(game_milliseconds),
        position.x, position.y, position.z);
    log_line(route_log, line);
    if (report_metrics) {
        report_metrics(name);
    }
}

void __cdecl benchmark_update_pads() {
    update_pads();
    const auto thread = GetCurrentThreadId();
    DWORD expected = 0;
    if (!route_owner.compare_exchange_strong(expected, thread) && expected != thread) {
        return;
    }
    if (phase == Phase::complete || engine<bool>(code_paused) || engine<bool>(user_paused)) {
        return;
    }

    const auto find_player = reinterpret_cast<std::uintptr_t(__cdecl*)(int)>(find_player_entry);
    const auto ped = find_player(0);
    const auto now = engine<std::uint32_t>(game_milliseconds);
    const auto cutscene = engine<std::uint8_t>(cutscene_running) != 0;
    const auto input_allowed = engine<std::uint16_t>(pad_zero + 0x10e) == 0;

    if (phase == Phase::waiting && cutscene) {
        phase = Phase::intro;
        emit("intro", ped);
    }
    if ((phase == Phase::waiting || phase == Phase::intro) && !cutscene && ped && input_allowed) {
        const auto position = position_of(ped);
        // Skip the first scripted teleport. Start at the playable bicycle alley.
        if (position.x > 2220.0f && position.x < 2250.0f && position.y > -1270.0f && position.y < -1250.0f) {
            phase = Phase::settle;
            began = now;
            emit("settle", ped);
        }
    }
    if (!ped || cutscene || !input_allowed) {
        return;
    }

    if (phase == Phase::settle && now - began >= 2000) {
        phase = Phase::stationary;
        began = now;
        emit("stationary", ped);
    }
    if (phase == Phase::stationary && now - began >= 8000) {
        walking_start = raster_count;
        phase = Phase::walking;
        began = now;
        emit("walking", ped);
    }
    if (phase == Phase::walking && now - began >= 16000) {
        phase = Phase::complete;
        emit_raster_intervals("stationary", 0, walking_start);
        emit_raster_intervals("walking", walking_start, raster_count);
        emit_raster_intervals("combined", 0, raster_count);
        emit("complete", ped);
        return;
    }

    auto& axes = engine<std::array<std::int16_t, 4>>(pad_zero);
    if (phase == Phase::settle || phase == Phase::stationary) {
        axes = {0, 0, 0, 0};
    } else if (phase == Phase::walking) {
        const auto elapsed = now - began;
        const std::int16_t side = elapsed < 10500 ? -125 : 0;
        const std::int16_t forward = elapsed < 10500 ? 0 : -125;
        axes = {side, forward, side, forward};
    }
}
}

bool add_benchmark_route(HANDLE log, void (*report)(const char*)) noexcept {
    constexpr std::array<std::uint8_t, 7> pad_bytes{0x56, 0x57, 0xe9, 0x36, 0x1a, 0xec, 0xff};
    constexpr std::array<std::uint8_t, 8> find_bytes{0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x7d, 0x07};
    constexpr std::array<std::uint8_t, 7> raster_bytes{0xa0, 0x94, 0x67, 0xba, 0x00, 0x84, 0xc0};
    if (std::memcmp(reinterpret_cast<const void*>(update_pads_entry), pad_bytes.data(), pad_bytes.size()) ||
        std::memcmp(reinterpret_cast<const void*>(find_player_entry), find_bytes.data(), find_bytes.size()) ||
        std::memcmp(reinterpret_cast<const void*>(show_raster_entry), raster_bytes.data(), raster_bytes.size())) {
        return false;
    }
    route_log = log;
    report_metrics = report;
    return MH_CreateHook(reinterpret_cast<void*>(update_pads_entry), reinterpret_cast<void*>(&benchmark_update_pads),
        reinterpret_cast<void**>(&update_pads)) == MH_OK &&
        MH_CreateHook(reinterpret_cast<void*>(show_raster_entry), reinterpret_cast<void*>(&benchmark_show_raster),
            reinterpret_cast<void**>(&show_raster)) == MH_OK;
}
}

