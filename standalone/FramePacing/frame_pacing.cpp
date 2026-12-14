#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "frame_pacing.hpp"
#include "frame_pacing_clock.hpp"
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace hyperion::gta {
namespace {
using Idle = void(__cdecl*)(void*);
using Routine = void(__cdecl*)();
using Clock = std::uint32_t(__cdecl*)();
constexpr std::uintptr_t image_base = 0x400000;
constexpr std::uintptr_t idle_entry = 0x53e920;
constexpr std::uintptr_t wait_end_entry = 0x53e94f;
constexpr std::uintptr_t ticks_entry = 0x561a80;
constexpr std::uintptr_t divisor_entry = 0x561a40;
constexpr std::uintptr_t last_frame_ms = 0xb72ca8;

struct Measures {
    unsigned count = 0;
    unsigned long long wall_ticks = 0;
    unsigned long long max_ticks = 0;
    unsigned long long cycles = 0;
};

struct Stamp {
    unsigned long long wall = 0;
    unsigned long long cycles = 0;
    bool have_cycles = false;
};

struct Stage {
    const char* name;
    std::uintptr_t address;
    std::array<std::uint8_t, 6> bytes;
    Routine stock = nullptr;
    Measures measures;
};

std::array<Stage, 6> stages{{
    {"game",         0x53bee0, {0x83, 0xec, 0x0c, 0x53, 0x56, 0x57}, nullptr, {}},
    {"streaming",    0x40e670, {0xa1, 0xb8, 0x4c, 0x8e, 0x00, 0xa3}, nullptr, {}},
    {"world",        0x5684a0, {0x56, 0x8b, 0x35, 0xc8, 0xac, 0xb9}, nullptr, {}},
    {"visibility",   0x5556e0, {0x51, 0xa1, 0x3c, 0xf0, 0xb6, 0x00}, nullptr, {}},
    {"pre_render",   0x553910, {0xa1, 0x40, 0x68, 0xb7, 0x00, 0x53}, nullptr, {}},
    {"render_scene", 0x53df40, {0xd9, 0x05, 0x2c, 0x13, 0xc8, 0x00}, nullptr, {}},
}};
Idle stock_idle = nullptr;
void* stock_wait_end = nullptr;
HANDLE telemetry = INVALID_HANDLE_VALUE;
HANDLE timer = nullptr;
unsigned long long hz = 0;
WaitGuard wait_guard;
std::atomic<DWORD> owner{0};
bool inside_idle = false;
bool waiting = false;
bool sleep_enabled = false;
Stamp started;
Measures stock_wait;
Measures frame;
Measures after_wait;
Stamp work_started;
unsigned slept = 0;
unsigned timer_errors = 0;
unsigned overshot = 0;
unsigned long long max_overshoot_ticks = 0;
constexpr std::size_t visibility_stage = 3;

Stamp stamp() noexcept {
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    Stamp result;
    result.wall = qpc.QuadPart;
    result.have_cycles = QueryThreadCycleTime(GetCurrentThread(), &result.cycles) != FALSE;
    return result;
}

void measure(Measures& total, Stamp begin, Stamp end) noexcept {
    const auto elapsed = end.wall - begin.wall;
    ++total.count;
    total.wall_ticks += elapsed;
    if (elapsed > total.max_ticks) {
        total.max_ticks = elapsed;
    }
    if (begin.have_cycles && end.have_cycles) {
        total.cycles += end.cycles - begin.cycles;
    }
}

void emit(const char* line) noexcept {
    if (telemetry != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(telemetry, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
    }
}

void report_stage(const char* phase, const char* stage, const Measures& measures) noexcept {
    char line[200];
    sprintf_s(line, "pacing phase=%s stage=%s n=%u wall_qpc=%llu max_qpc=%llu thread_cycles=%llu\n",
        phase, stage, measures.count, measures.wall_ticks, measures.max_ticks, measures.cycles);
    emit(line);
}

bool matches(std::uintptr_t va, const auto& bytes) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    const auto at = reinterpret_cast<const void*>(va);
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (VirtualQuery(at, &region, sizeof(region)) != sizeof(region) || region.State != MEM_COMMIT ||
        reinterpret_cast<std::uintptr_t>(region.AllocationBase) != base ||
        (region.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
        return false;
    }
    const auto available = region.RegionSize - (va - reinterpret_cast<std::uintptr_t>(region.BaseAddress));
    return available >= bytes.size() && std::memcmp(at, bytes.data(), bytes.size()) == 0;
}

bool trial_image() noexcept {
    wchar_t actual[MAX_PATH]{};
    wchar_t expected[MAX_PATH]{};
    wchar_t mode[32]{};
    const auto length = GetModuleFileNameW(nullptr, actual, MAX_PATH);
    const auto expected_length = GetEnvironmentVariableW(L"HYPERION_GTA_EXE", expected, MAX_PATH);
    const auto mode_length = GetEnvironmentVariableW(L"HYPERION_GTA_MODE", mode, 32);
    constexpr wchar_t parallel[] = L"\\POC\\Parallel-GTA-Test\\gta_sa.exe";
    constexpr wchar_t pacing[] = L"\\POC\\Pacing-GTA-Test\\gta_sa.exe";
    const auto suffix = [&](const wchar_t* name) {
        const auto size = std::wcslen(name);
        return length >= size && _wcsicmp(actual + length - size, name) == 0;
    };
    return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == image_base &&
        length && length < MAX_PATH && expected_length == length &&
        _wcsicmp(actual, expected) == 0 && mode_length && mode_length < 32 &&
        (suffix(parallel) || suffix(pacing));
}

void wait_before_stock() noexcept {
    if (!sleep_enabled) {
        return;
    }
    const auto divider = reinterpret_cast<Clock>(divisor_entry)();
    if (divider != hz / 1000u || !divider) {
        return;
    }
    const auto tick = reinterpret_cast<Clock>(ticks_entry)();
    const auto previous = *reinterpret_cast<const volatile std::uint32_t*>(last_frame_ms);
    const auto remaining = ticks_until_frame(tick, divider, previous);
    const auto wait_100ns = static_cast<long long>(remaining * 10000000ull / hz) - wait_guard.slack();
    if (wait_100ns < 3000) {
        return;
    }

    LARGE_INTEGER due{};
    due.QuadPart = -wait_100ns;
    if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
        WaitForSingleObject(timer, 16) != WAIT_OBJECT_0) {
        ++timer_errors;
        sleep_enabled = false;
        CancelWaitableTimer(timer);
        emit("pacing fallback=waitable-timer-failed\n");
        return;
    }
    ++slept;
    const auto elapsed = reinterpret_cast<Clock>(ticks_entry)() - tick;
    unsigned late_100ns = 0;
    if (elapsed > remaining) {
        ++overshot;
        const auto late = elapsed - remaining;
        if (late > max_overshoot_ticks) {
            max_overshoot_ticks = late;
        }
        late_100ns = static_cast<unsigned>(std::min(30000ull, late * 10000000ull / hz));
    }
    if (!wait_guard.observe(late_100ns)) {
        sleep_enabled = false;
        emit("pacing fallback=repeated-late-wake\n");
    }
}

void __cdecl record_stock_wait_end() noexcept {
    if (GetCurrentThreadId() == owner.load(std::memory_order_acquire) && inside_idle && waiting) {
        work_started = stamp();
        measure(stock_wait, started, work_started);
        waiting = false;
    }
}

__declspec(naked) void wait_end_bridge() {
    __asm {
        pushfd
        pushad
        mov ebx, esp
        sub esp, 527
        and esp, 0fffffff0h
        fxsave [esp]
        call record_stock_wait_end
        fxrstor [esp]
        mov esp, ebx
        popad
        popfd
        jmp dword ptr [stock_wait_end]
    }
}

void __cdecl idle_probe(void* argument) {
    const auto thread = GetCurrentThreadId();
    auto current = owner.load(std::memory_order_acquire);
    if (!current && owner.compare_exchange_strong(current, thread)) {
        current = thread;
    }
    if (thread != current || inside_idle) {
        stock_idle(argument);
        return;
    }
    inside_idle = true;
    waiting = true;
    started = stamp();
    wait_before_stock();
    stock_idle(argument);
    const auto ended = stamp();
    measure(frame, started, ended);
    if (!waiting) {
        measure(after_wait, work_started, ended);
    }
    inside_idle = false;
    waiting = false;
    if (frame.count == 1 || frame.count % 512 == 0) {
        report_frame_pacing("periodic");
    }
}

template<std::size_t index>
void __cdecl stage_probe() {
    auto& stage = stages[index];
    if (GetCurrentThreadId() != owner.load(std::memory_order_acquire) || !inside_idle) {
        stage.stock();
        return;
    }
    const auto begin = stamp();
    stage.stock();
    measure(stage.measures, begin, stamp());
}
}

void report_frame_pacing(const char* phase) noexcept {
    if (GetCurrentThreadId() != owner.load(std::memory_order_acquire)) {
        return;
    }
    report_stage(phase, "frame", frame);
    report_stage(phase, "limiter", stock_wait);
    report_stage(phase, "after_limiter", after_wait);
    for (const auto& stage : stages) {
        if (stage.stock) {
            report_stage(phase, stage.name, stage.measures);
        }
    }

    char line[232];
    sprintf_s(line, "pacing phase=%s enabled=%u slept=%u errors=%u overshot=%u max_overshoot_qpc=%llu"
        " frequency=%llu guard_us=%u\n",
        phase, sleep_enabled ? 1u : 0u, slept, timer_errors, overshot, max_overshoot_ticks, hz, wait_guard.slack() / 10);
    emit(line);
}

bool add_frame_pacing(HANDLE log, bool sleep, unsigned guard_us, bool include_visibility_probe) noexcept {
    constexpr std::array<std::uint8_t, 54> expected_idle{
        0x83, 0xec, 0x08, 0xe8, 0x58, 0x31, 0x02, 0x00, 0xe8, 0x13, 0x31, 0x02, 0x00,
        0x56, 0x8b, 0xff, 0xe8, 0x4b, 0x31, 0x02, 0x00, 0x8b, 0xf0, 0xe8, 0x04, 0x31,
        0x02, 0x00, 0x8b, 0xc8, 0x33, 0xd2, 0x8b, 0xc6, 0xf7, 0xf1, 0x2b, 0x05, 0xa8,
        0x2c, 0xb7, 0x00, 0x83, 0xf8, 0x0e, 0x72, 0xe1, 0xe8, 0x2c, 0x31, 0x02, 0x00,
        0x8b, 0xf0};
    constexpr std::array<std::uint8_t, 28> expected_clock{
        0x83, 0xec, 0x08, 0x8d, 0x44, 0x24, 0x00, 0x50, 0xff, 0x15, 0xc8, 0x80, 0x85, 0x00,
        0x8b, 0x44, 0x24, 0x00, 0x2b, 0x05, 0x38, 0xcb, 0xb7, 0x00, 0x83, 0xc4, 0x08, 0xc3};
    constexpr std::array<std::uint8_t, 6> expected_divisor{0xa1, 0x2c, 0xcb, 0xb7, 0x00, 0xc3};
    LARGE_INTEGER frequency{};
    if (!trial_image() || !matches(idle_entry, expected_idle) || !matches(ticks_entry, expected_clock) ||
        !matches(divisor_entry, expected_divisor) || !QueryPerformanceFrequency(&frequency) ||
        frequency.QuadPart < 1000 || guard_us < 300 || guard_us > 3000) {
        return false;
    }
    for (std::size_t i = 0; i < stages.size(); ++i) {
        if ((i != visibility_stage || include_visibility_probe) && !matches(stages[i].address, stages[i].bytes)) {
            return false;
        }
    }

    std::array<Routine, stages.size()> probes{
        &stage_probe<0>, &stage_probe<1>, &stage_probe<2>, &stage_probe<3>, &stage_probe<4>, &stage_probe<5>};
    if (MH_CreateHook(reinterpret_cast<void*>(idle_entry), reinterpret_cast<void*>(&idle_probe),
            reinterpret_cast<void**>(&stock_idle)) != MH_OK ||
        MH_CreateHook(reinterpret_cast<void*>(wait_end_entry), reinterpret_cast<void*>(&wait_end_bridge),
            &stock_wait_end) != MH_OK) {
        return false;
    }
    for (std::size_t i = 0; i < stages.size(); ++i) {
        if (i == visibility_stage && !include_visibility_probe) {
            continue;
        }
        auto& stage = stages[i];
        if (MH_CreateHook(reinterpret_cast<void*>(stage.address), reinterpret_cast<void*>(probes[i]),
                reinterpret_cast<void**>(&stage.stock)) != MH_OK) {
            return false;
        }
    }

    hz = frequency.QuadPart;
    telemetry = log;
    wait_guard = WaitGuard(10 * guard_us);
    if (sleep) {
        // The process owns this timer until exit. No process-wide timer policy changes.
        timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_MODIFY_STATE | SYNCHRONIZE);
        sleep_enabled = timer != nullptr;
        if (!sleep_enabled) {
            ++timer_errors;
        }
    }
    char line[120];
    sprintf_s(line, "pacing configured sleep=%u enabled=%u guard_us=%u qpc_hz=%llu\n",
        sleep ? 1u : 0u, sleep_enabled ? 1u : 0u, guard_us, hz);
    emit(line);
    return true;
}
}
