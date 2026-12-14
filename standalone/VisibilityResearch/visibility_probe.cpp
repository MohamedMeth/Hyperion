#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "visibility_probe.hpp"
#include "lod_sector.hpp"
#include "regular_sector.hpp"
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace hyperion::gta {
namespace {
using Routine = void(__cdecl*)();
using Sector = void(__cdecl*)(int, int);
using Sphere = bool(__thiscall*)(void*);
constexpr std::uintptr_t image_base = 0x400000;
constexpr std::uintptr_t lod_grid = 0xb99eb8;
constexpr std::uintptr_t camera_heading = 0xb7684c;
constexpr std::uintptr_t camera_position = 0xb76870;
constexpr std::uintptr_t regular_grid = 0xb7d0b8;
constexpr std::uintptr_t repeat_grid = 0xb992b8;
const auto setup_sector = reinterpret_cast<Sector>(0x553540);
constexpr unsigned frame_stride = 128;
constexpr unsigned repeat_capacity = 4096;

Routine stock_visibility = nullptr;
Routine stock_world = nullptr;
Routine stock_lod_lists = nullptr;
Sector stock_sector = nullptr;
Sector stock_lod = nullptr;
Sphere stock_on_screen = nullptr;

HANDLE telemetry = INVALID_HANDLE_VALUE;
bool skip_empty = false;
bool skip_regular = false;
bool observe_regular = false;
std::atomic<bool> foreign_renderer{};
std::atomic<DWORD> renderer_thread{};
thread_local bool in_visibility = false;
thread_local bool sampling = false;
std::uint64_t frame_count = 0;
std::uint64_t regular_checked = 0;
std::uint64_t regular_empty = 0;
std::uint64_t regular_skipped = 0;
std::uint64_t lod_visited = 0;
std::uint64_t lod_empty = 0;
std::uint64_t lod_skipped = 0;
std::uint64_t sphere_repeats = 0;
std::uint64_t sphere_disagreements = 0;

struct Measure {
    unsigned long long count = 0;
    unsigned long long ticks = 0;
    unsigned long long cycles = 0;
    unsigned long long max_ticks = 0;
};

struct Stamp {
    unsigned long long ticks = 0;
    unsigned long long cycles = 0;
    bool has_cycles = false;
};

Measure visibility;
Measure world;
Measure lod_lists;
Measure sector;
Measure lod;
Measure on_screen;

struct Seen {
    std::uint64_t frame = 0;
    void* entity = nullptr;
    bool on_screen = false;
};
std::array<Seen, repeat_capacity> observed{};

Stamp stamp() noexcept {
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    Stamp s;
    s.ticks = counter.QuadPart;
    s.has_cycles = QueryThreadCycleTime(GetCurrentThread(), &s.cycles) != FALSE;
    return s;
}

void measure(Measure& stage, const Stamp& start) noexcept {
    const auto end = stamp();
    const auto elapsed = end.ticks - start.ticks;
    ++stage.count;
    stage.ticks += elapsed;
    if (elapsed > stage.max_ticks) {
        stage.max_ticks = elapsed;
    }
    if (start.has_cycles && end.has_cycles) {
        stage.cycles += end.cycles - start.cycles;
    }
}

void emit(const char* line) noexcept {
    if (telemetry != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(telemetry, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
    }
}

void log_stage(const char* phase, const char* name, const Measure& stage) noexcept {
    char line[230];
    sprintf_s(line, "visibility phase=%s stage=%s n=%llu wall_qpc=%llu max_qpc=%llu thread_cycles=%llu\n",
        phase, name, stage.count, stage.ticks, stage.max_ticks, stage.cycles);
    emit(line);
}

std::uint16_t x87_control() noexcept {
    std::uint16_t control;
    __asm fnstcw control
    return control;
}

void __cdecl visibility_probe() {
    const auto thread = GetCurrentThreadId();
    DWORD unassigned = 0;
    renderer_thread.compare_exchange_strong(unassigned, thread);
    if (renderer_thread.load() != thread) {
        foreign_renderer.store(true);
        stock_visibility();
        return;
    }
    if (in_visibility) {
        stock_visibility();
        return;
    }

    in_visibility = true;
    ++frame_count;
    sampling = (frame_count - 1) % frame_stride == 0;
    const auto start = sampling ? stamp() : Stamp{};
    stock_visibility();
    if (sampling) {
        measure(visibility, start);
    }
    sampling = false;
    in_visibility = false;

    if (frame_count == 1 || frame_count % 512 == 0) {
        report_visibility("periodic");
    }
}

void __cdecl world_probe() {
    const auto start = sampling ? stamp() : Stamp{};
    stock_world();
    if (sampling) {
        measure(world, start);
    }
}

void __cdecl lod_lists_probe() {
    const auto start = sampling ? stamp() : Stamp{};
    stock_lod_lists();
    if (sampling) {
        measure(lod_lists, start);
    }
}

void __cdecl sector_probe(int x, int y) {
    const auto start = sampling ? stamp() : Stamp{};
    if (in_visibility && observe_regular && (skip_regular || sampling) && !foreign_renderer.load()) {
        const auto id = regular_sector(x, y);
        if (id) {
            ++regular_checked;
            const auto* regular = reinterpret_cast<const volatile std::uintptr_t*>(regular_grid);
            const auto* repeat = reinterpret_cast<const volatile std::uintptr_t*>(repeat_grid);
            if (regular_sector_is_empty(id, regular, repeat)) {
                ++regular_empty;
                const auto* position = reinterpret_cast<const volatile std::uint32_t*>(camera_position);
                const auto* heading = reinterpret_cast<const volatile std::uint32_t*>(camera_heading);
                if (skip_regular && regular_math_guard(x87_control(), position[0], position[1], *heading)) {
                    // Keep stock's observable writes of the five shared list pointers.
                    setup_sector(x, y);
                    ++regular_skipped;
                    if (sampling) measure(sector, start);
                    return;
                }
            }
        }
    }
    stock_sector(x, y);
    if (sampling) {
        measure(sector, start);
    }
}

void __cdecl lod_probe(int x, int y) {
    const auto index = lod_sector_index(x, y);
    const auto start = sampling ? stamp() : Stamp{};
    if (in_visibility && index < lod_grid_cells) {
        const auto* heads = reinterpret_cast<const volatile std::uintptr_t*>(lod_grid);
        const auto head = heads[index];
        ++lod_visited;
        if (!head) {
            ++lod_empty;
            if (skip_empty && !foreign_renderer.load() && can_skip_empty_lod(index, head, x87_control())) {
                ++lod_skipped;
                if (sampling) {
                    measure(lod, start);
                }
                return;
            }
        }
    }

    stock_lod(x, y);
    if (sampling) {
        measure(lod, start);
    }
}

bool __fastcall on_screen_probe(void* entity, void*) {
    if (!sampling) {
        return stock_on_screen(entity);
    }

    const auto start = stamp();
    const auto result = stock_on_screen(entity);
    measure(on_screen, start);

    auto key = reinterpret_cast<std::uintptr_t>(entity) >> 4;
    key ^= key >> 11;
    auto& seen = observed[key & (repeat_capacity - 1)];
    if (seen.frame == frame_count && seen.entity == entity) {
        ++sphere_repeats;
        if (seen.on_screen != result) {
            ++sphere_disagreements;
        }
    }
    seen = {frame_count, entity, result};
    return result;
}

bool image_memory(std::uintptr_t address, std::size_t bytes) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    const auto at = reinterpret_cast<const void*>(address);
    if (VirtualQuery(at, &region, sizeof(region)) != sizeof(region) || region.State != MEM_COMMIT ||
        reinterpret_cast<std::uintptr_t>(region.AllocationBase) != image_base ||
        (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
        return false;
    }
    const auto available = region.RegionSize - (address - reinterpret_cast<std::uintptr_t>(region.BaseAddress));
    return available >= bytes;
}

bool match(std::uintptr_t address, const auto& bytes) noexcept {
    const auto at = reinterpret_cast<const void*>(address);
    return image_memory(address, bytes.size()) && std::memcmp(at, bytes.data(), bytes.size()) == 0;
}

bool trial_image(bool skip_lod, bool skip_regular_sectors) noexcept {
    wchar_t path[MAX_PATH]{}, expected[MAX_PATH]{}, mode[24]{};
    const auto size = GetModuleFileNameW(nullptr, path, MAX_PATH);
    const auto expected_size = GetEnvironmentVariableW(L"HYPERION_GTA_EXE", expected, MAX_PATH);
    const auto mode_size = GetEnvironmentVariableW(L"HYPERION_GTA_MODE", mode, static_cast<DWORD>(std::size(mode)));
    constexpr wchar_t suffix[] = L"\\POC\\Parallel-GTA-Test\\gta_sa.exe";
    constexpr auto length = std::size(suffix) - 1;
    if (mode_size == 0 || mode_size >= std::size(mode)) {
        return false;
    }
    for (auto& character : mode) {
        if (character >= L'A' && character <= L'Z') {
            character = static_cast<wchar_t>(character + L'a' - L'A');
        }
    }
    return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == image_base &&
        size >= length && size < MAX_PATH && expected_size == size &&
        _wcsicmp(path, expected) == 0 &&
        _wcsicmp(path + size - length, suffix) == 0 &&
        visibility_launch_mode(std::wstring_view(mode, mode_size), skip_lod, skip_regular_sectors);
}

template<class Detour, class Original>
bool add_hook(std::uintptr_t address, Detour detour, Original& original) noexcept {
    return MH_CreateHook(reinterpret_cast<void*>(address), reinterpret_cast<void*>(detour),
        reinterpret_cast<void**>(&original)) == MH_OK;
}
}

void report_visibility(const char* phase) noexcept {
    if (renderer_thread.load() != GetCurrentThreadId()) {
        return;
    }
    log_stage(phase, "construct", visibility);
    log_stage(phase, "scan_world", world);
    log_stage(phase, "scan_sector", sector);
    log_stage(phase, "scan_lod", lod);
    log_stage(phase, "lod_lists", lod_lists);
    log_stage(phase, "entity_on_screen", on_screen);
    char line[295];
    sprintf_s(line, "visibility phase=%s frames=%llu sample_stride=%u lod_visited=%llu lod_empty=%llu "
        "lod_skipped=%llu repeats=%llu repeat_disagreements=%llu\n",
        phase, frame_count, frame_stride, lod_visited, lod_empty, lod_skipped, sphere_repeats, sphere_disagreements);
    emit(line);
    sprintf_s(line, "visibility phase=%s regular_checked=%llu regular_empty=%llu regular_skipped=%llu foreign_renderer=%u\n",
        phase, regular_checked, regular_empty, regular_skipped, static_cast<unsigned>(foreign_renderer.load()));
    emit(line);
}

bool add_visibility_probe(HANDLE log, bool skip_empty_lod, bool skip_empty_regular) noexcept {
    constexpr std::array<std::uint8_t, 6> construct_bytes{0x51,0xa1,0x3c,0xf0,0xb6,0x00};
    constexpr std::array<std::uint8_t, 11> world_bytes{0xa1,0x94,0x68,0xb7,0x00,0x81,0xec,0xec,0x00,0x00,0x00};
    constexpr std::array<std::uint8_t, 6> sector_bytes{0x83,0xec,0x0c,0x53,0x55,0x56};
    constexpr std::array<std::uint8_t, 12> lod_bytes{0x8b,0x4c,0x24,0x04,0x85,0xc9,0x0f,0x8c,0x36,0x01,0x00,0x00};
    constexpr std::array<std::uint8_t, 9> lod_head{0x8d,0x14,0x95,0xb8,0x9e,0xb9,0x00,0xd8,0x0d};
    constexpr std::array<std::uint8_t, 6> lod_empty_branch{0x85,0xff,0x74,0x77,0x56,0x8d};
    constexpr std::array<std::uint8_t, 7> lod_index_bytes{0x8b,0xd0,0x6b,0xd2,0x1e,0x03,0xd1};
    constexpr std::array<std::uint8_t, 3> lod_empty_return{0x5f,0x5b,0xc3};
    constexpr std::array<std::uint8_t, 5> lod_angle_call{0xe8,0x8f,0x7f,0xfe,0xff};
    constexpr std::array<std::uint8_t, 6> lod_list_bytes{0x51,0x53,0x55,0x56,0x57,0x8b};
    constexpr std::array<std::uint8_t, 6> on_screen_bytes{0x83,0xec,0x10,0x56,0x8b,0xf1};

    constexpr std::array<std::uint8_t, 153> regular_before_setup{
        0x8b,0x74,0x24,0x1c,0x8d,0x46,0xc4,0x89,0x44,0x24,0x1c,0xdb,0x44,0x24,
        0x1c,0x57,0x8b,0x7c,0x24,0x24,0x8d,0x4f,0xc4,0xd8,0x0d,0x40,0x8b,0x85,
        0x00,0x89,0x4c,0x24,0x20,0x32,0xdb,0xd8,0x05,0xe8,0x8f,0x85,0x00,0xd8,
        0x25,0x70,0x68,0xb7,0x00,0xdb,0x44,0x24,0x20,0xd8,0x0d,0x40,0x8b,0x85,
        0x00,0xd8,0x05,0xe8,0x8f,0x85,0x00,0xd8,0x25,0x74,0x68,0xb7,0x00,0xd9,
        0xc0,0xd8,0xc9,0xd9,0xc2,0xd8,0xcb,0xde,0xc1,0xd8,0x1d,0xa4,0x9a,0x85,
        0x00,0xdf,0xe0,0xf6,0xc4,0x05,0x7a,0x06,0xdd,0xd8,0xdd,0xd8,0xeb,0x2e,
        0xd9,0xc9,0xd9,0xe0,0xd9,0xc9,0xd9,0xf3,0xd8,0x25,0x4c,0x68,0xb7,0x00,
        0xd9,0x5c,0x24,0x20,0x8b,0x54,0x24,0x20,0x52,0xe8,0x8c,0x82,0xfe,0xff,
        0xd9,0xe1,0xd8,0x1d,0x10,0x3e,0x86,0x00,0x83,0xc4,0x04,0xdf,0xe0,0xf6,
        0xc4,0x05,0x7a,0x02,0xb3,0x01,0x57,0x56,0xe8,0x61,0xec,0xff,0xff,
    };
    constexpr std::array<std::uint8_t, 49> regular_list_checks{
        0x83,0xc4,0x08,0xc7,0x44,0x24,0x24,0xc8,0xe0,0xc8,0x00,0xc7,0x44,0x24,
        0x14,0x05,0x00,0x00,0x00,0xbd,0xff,0xff,0xfd,0xff,0x8b,0x44,0x24,0x24,
        0x8b,0x00,0x85,0xc0,0x0f,0x84,0xd8,0x01,0x00,0x00,0x8b,0x38,0x85,0xff,
        0x0f,0x84,0xce,0x01,0x00,0x00,0x90,
    };
    constexpr std::array<std::uint8_t, 34> regular_loop_exit{
        0x8b,0x4c,0x24,0x24,0x8b,0x44,0x24,0x14,0x83,0xc1,0x04,0x48,0x89,0x4c,
        0x24,0x24,0x89,0x44,0x24,0x14,0x0f,0x85,0x00,0xfe,0xff,0xff,0x5f,0x5e,
        0x5d,0x5b,0x83,0xc4,0x0c,0xc3,
    };
    constexpr std::array<std::uint8_t, 139> regular_setup{
        0x8b,0x54,0x24,0x08,0x8b,0x4c,0x24,0x04,0x56,0x8b,0xc2,0x83,0xe0,0x0f,
        0xc1,0xe0,0x04,0x8b,0xf1,0x83,0xe6,0x0f,0x03,0xc6,0x8d,0x34,0x40,0x33,
        0xc0,0x3b,0xc8,0x8d,0x34,0xb5,0xb8,0x92,0xb9,0x00,0x7c,0x3f,0x3b,0xd0,
        0x7c,0x3b,0x83,0xf9,0x78,0x7d,0x36,0x83,0xfa,0x78,0x7d,0x31,0x52,0x51,
        0xe8,0xe3,0x3c,0xeb,0xff,0x8d,0x4e,0x08,0x89,0x35,0xd0,0xe0,0xc8,0x00,
        0x83,0xc6,0x04,0x83,0xc4,0x08,0xa3,0xc8,0xe0,0xc8,0x00,0x83,0xc0,0x04,
        0x89,0x35,0xd4,0xe0,0xc8,0x00,0x89,0x0d,0xcc,0xe0,0xc8,0x00,0xa3,0xd8,
        0xe0,0xc8,0x00,0x5e,0xc3,0x8d,0x56,0x08,0x89,0x35,0xd0,0xe0,0xc8,0x00,
        0x83,0xc6,0x04,0x89,0x35,0xd4,0xe0,0xc8,0x00,0xa3,0xc8,0xe0,0xc8,0x00,
        0x89,0x15,0xcc,0xe0,0xc8,0x00,0xa3,0xd8,0xe0,0xc8,0x00,0x5e,0xc3,
    };
    constexpr std::array<std::uint8_t, 5> regular_lookup_thunk{
        0xe9,0xbb,0xf5,0x15,0x01,
    };
    constexpr std::array<std::uint8_t, 61> regular_lookup{
        0x8b,0x44,0x24,0x04,0x33,0xc9,0x85,0xc0,0x0f,0x9e,0xc1,0x49,0x23,0xc8,
        0x83,0xf9,0x77,0x7c,0x05,0xb9,0x77,0x00,0x00,0x00,0x8b,0x44,0x24,0x08,
        0x33,0xd2,0x85,0xc0,0x0f,0x9e,0xc2,0x4a,0x23,0xc2,0x83,0xf8,0x77,0x7c,
        0x05,0xb8,0x77,0x00,0x00,0x00,0x6b,0xc0,0x78,0x03,0xc1,0x8d,0x04,0xc5,
        0xb8,0xd0,0xb7,0x00,0xc3,
    };

    constexpr std::array<std::uint8_t, 132> regular_angle_helper{
        0xd9,0x44,0x24,0x04,0xd9,0x05,0xc0,0x3a,0x86,0x00,0xd8,0xd9,0xdf,0xe0,
        0xf6,0xc4,0x41,0x75,0x0a,0xdd,0xd8,0xd9,0x05,0xc0,0x3a,0x86,0x00,0xeb,
        0x53,0xd9,0x05,0xe8,0x8f,0x85,0x00,0xd8,0xd9,0xdf,0xe0,0xf6,0xc4,0x05,
        0x7a,0x0a,0xdd,0xd8,0xd9,0x05,0xe8,0x8f,0x85,0x00,0xeb,0x1a,0xd8,0x15,
        0xb8,0x8c,0x85,0x00,0xdf,0xe0,0xf6,0xc4,0x01,0x75,0x20,0xeb,0x0b,0x8d,
        0xa4,0x24,0x00,0x00,0x00,0x00,0x8d,0x64,0x24,0x00,0xd8,0x25,0xbc,0x8c,
        0x85,0x00,0xd8,0x15,0xb8,0x8c,0x85,0x00,0xdf,0xe0,0xf6,0xc4,0x01,0x74,
        0xed,0xd8,0x15,0xc0,0x8c,0x85,0x00,0xdf,0xe0,0xf6,0xc4,0x05,0x7a,0x13,
        0xd8,0x05,0xbc,0x8c,0x85,0x00,0xd8,0x15,0xc0,0x8c,0x85,0x00,0xdf,0xe0,
        0xf6,0xc4,0x05,0x7b,0xed,0xc3,
    };

    const bool regular_valid = image_memory(regular_grid, regular_words * sizeof(void*)) &&
        image_memory(repeat_grid, repeat_words * sizeof(void*)) &&
        image_memory(camera_heading, sizeof(std::uint32_t)) &&
        image_memory(camera_position, 2 * sizeof(std::uint32_t)) &&
        image_memory(0xc8e0c8, 5 * sizeof(void*)) &&
        match(0x554846, regular_before_setup) && match(0x5548df, regular_list_checks) &&
        match(0x554add, regular_loop_exit) && match(0x553540, regular_setup) &&
        match(0x407260, regular_lookup_thunk) && match(0x1566820, regular_lookup) &&
        match(0x53cb50, regular_angle_helper);
    if (!log || log == INVALID_HANDLE_VALUE || !trial_image(skip_empty_lod, skip_empty_regular) ||
        (skip_empty_regular && !regular_valid) ||
        !image_memory(lod_grid, lod_grid_cells * sizeof(void*)) ||
        !match(0x5556e0, construct_bytes) || !match(0x554fe0, world_bytes) ||
        !match(0x554840, sector_bytes) || !match(0x554b10, lod_bytes) ||
        !match(0x554b54, lod_head) || !match(0x554bd5, lod_empty_branch) ||
        !match(0x554b3a, lod_index_bytes) || !match(0x554c50, lod_empty_return) ||
        !match(0x554bbc, lod_angle_call) ||
        !match(0x553770, lod_list_bytes) || !match(0x534540, on_screen_bytes)) {
        return false;
    }

    telemetry = log;
    skip_empty = skip_empty_lod;
    skip_regular = skip_empty_regular;
    observe_regular = regular_valid;
    return add_hook(0x5556e0, &visibility_probe, stock_visibility) &&
        add_hook(0x554fe0, &world_probe, stock_world) &&
        add_hook(0x554840, &sector_probe, stock_sector) &&
        add_hook(0x554b10, &lod_probe, stock_lod) &&
        add_hook(0x553770, &lod_lists_probe, stock_lod_lists) &&
        add_hook(0x534540, &on_screen_probe, stock_on_screen);
}
}


