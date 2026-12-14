#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "shadow_edge_adapter.hpp"
#include "shadow_index.hpp"
#include <MinHook.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>

namespace hyperion::gta {
namespace {
constexpr std::uintptr_t game_base = 0x400000;
constexpr std::uintptr_t vehicle_entry = 0x70fae0;
constexpr std::uintptr_t object_entry = 0x710310;
constexpr std::uintptr_t toggle_entry = 0x70fa70;
constexpr std::uintptr_t edge_buffer_slot = 0xc6a170;
constexpr std::size_t edge_capacity = 0x6000 / sizeof(shadow::Edge);
constexpr std::size_t index_threshold = 48;
constexpr std::array<std::uintptr_t, 6> known_returns{
    0x70ff01, 0x70ff15, 0x70ff27, 0x7106db, 0x7106ef, 0x710701
};
// Retail callers do not consume a helper result in EAX, EDX, ECX or flags.
constexpr std::array<std::array<std::uint8_t, 10>, 6> known_continuations{{
    {0x8b,0x4c,0x24,0x18,0x8b,0x7c,0x24,0x24,0x51,0x8d},
    {0x8b,0x54,0x24,0x20,0x8b,0x7c,0x24,0x1c,0x52,0x8d},
    {0x8b,0x46,0x0c,0x8b,0x56,0x08,0x8d,0x48,0x03,0x83},
    {0x8b,0x4c,0x24,0x20,0x8b,0x7c,0x24,0x14,0x51,0x8d},
    {0x8b,0x54,0x24,0x1c,0x8b,0x7c,0x24,0x24,0x52,0x8d},
    {0x8b,0x46,0x0c,0x8b,0x56,0x08,0x8d,0x48,0x03,0x83},
}};

using Builder = bool (__cdecl*)(void*, std::uint32_t);
Builder stock_vehicle;
Builder stock_object;
void* stock_toggle;
HANDLE output;
ShadowEdgeMode mode;
std::atomic<DWORD> owner{};
std::atomic<bool> foreign_builder{};
shadow::Index index;
std::array<shadow::Edge, shadow::Index::maximum> audit_edges;
std::uint64_t builders = 0;
std::uint64_t calls = 0;
std::uint64_t audited = 0;
std::uint64_t audited_builders = 0;
std::uint64_t applied = 0;
std::uint64_t discarded = 0;
std::uint64_t elapsed_qpc = 0;
std::uint64_t elapsed_cycles = 0;
std::uint16_t peak = 0;
bool failed = false;
bool reported_foreign_builder = false;

struct Scope {
    bool audit;
    shadow::Edge* edges = nullptr;
    std::uint16_t* count = nullptr;
    std::uint16_t audit_count = 0;
    bool indexed = false;
    bool pending = false;
    bool compared = false;
    bool eligible = true;
};

thread_local Scope* active;

void report() noexcept {
    char line[300];
    const auto length = sprintf_s(line,
        "shadow mode=%u builders=%llu toggles=%llu audited=%llu audited_builders=%llu matches_applied=%llu"
        " pending_discarded=%llu peak_edges=%u failed=%u foreign_builder=%u builder_qpc=%llu builder_cycles=%llu\n",
        static_cast<unsigned>(mode), builders, calls, audited, audited_builders, applied, discarded,
        static_cast<unsigned>(peak), static_cast<unsigned>(failed), static_cast<unsigned>(foreign_builder.load()),
        elapsed_qpc, elapsed_cycles);
    DWORD written;
    if (length > 0) {
        WriteFile(output, line, static_cast<DWORD>(length), &written, nullptr);
    }
}

bool known_caller(std::uintptr_t at) noexcept {
    return std::ranges::find(known_returns, at) != known_returns.end();
}

bool __cdecl try_shadow_edge(shadow::Edge* edges, std::uint16_t* count,
    unsigned a, unsigned b, std::uintptr_t caller) noexcept {
    if (!active || failed || !active->eligible || foreign_builder.load()) {
        return false;
    }

    auto& scope = *active;
    if (!count || !edges || !known_caller(caller) ||
        edges != *reinterpret_cast<shadow::Edge* const volatile*>(edge_buffer_slot)) {
        // Stock may change the shared edge list on an unverified path. Drop
        // the scope rather than reusing a potentially stale side index.
        scope.eligible = false;
        index.invalidate();
        return false;
    }
    const auto size = *count;
    ++calls;
    peak = (std::max)(peak, size);
    if (size >= edge_capacity || (scope.edges && (scope.edges != edges || scope.count != count))) {
        failed = true;
        return false;
    }
    scope.edges = edges;
    scope.count = count;

    // The previous audited input went through stock. Confirm its output at the
    // next validated call, before computing a new audited result.
    if (scope.pending) {
        scope.pending = false;
        if (size != scope.audit_count ||
            std::memcmp(edges, audit_edges.data(), sizeof(shadow::Edge) * size) != 0) {
            failed = true;
            return false;
        }
        ++audited;
        scope.compared = true;
    }

    if (mode == ShadowEdgeMode::observe || size >= shadow::Index::maximum) {
        index.invalidate();
        scope.indexed = false;
        return false;
    }

    const shadow::Edge edge{static_cast<std::uint16_t>(a), static_cast<std::uint16_t>(b)};
    if (scope.audit) {
        if (!scope.indexed) {
            if (size < index_threshold) {
                return false;
            }
            std::copy_n(edges, size, audit_edges.begin());
            scope.audit_count = size;
            scope.indexed = index.seed(audit_edges, size);
        }
        scope.pending = scope.indexed && index.try_toggle(audit_edges, scope.audit_count, edge);
        if (!scope.pending) {
            scope.indexed = false;
        }
        return false;
    }

    const std::span dense{edges, edge_capacity};
    if (!scope.indexed) {
        if (size < index_threshold) {
            return false;
        }
        scope.indexed = index.seed(dense, size);
    }
    if (!scope.indexed || !index.try_toggle(dense, *count, edge)) {
        index.invalidate();
        scope.indexed = false;
        return false;
    }
    ++applied;
    return true;
}

// The retail internal helper takes ECX=edge buffer, EDX=count pointer,
// DI=endpoint A and a word in its first stack argument=endpoint B.
__declspec(naked) void toggle_probe() {
    __asm {
        pushfd
        pushad
        mov ebx, esp
        sub esp, 527
        and esp, 0xfffffff0
        fxsave [esp]
        push dword ptr [ebx+36]
        movzx eax, word ptr [ebx+40]
        push eax
        movzx eax, word ptr [ebx]
        push eax
        push dword ptr [ebx+20]
        push dword ptr [ebx+24]
        call try_shadow_edge
        add esp, 20
        fxrstor [esp]
        mov esp, ebx
        test al, al
        jz fallback
        popad
        popfd
        ret
    fallback:
        popad
        popfd
        jmp dword ptr [stock_toggle]
    }
}

bool run_builder(Builder builder, void* object, std::uint32_t argument) {
    const auto current_thread = GetCurrentThreadId();
    DWORD expected = 0;
    owner.compare_exchange_strong(expected, current_thread);
    if (active) {
        active->eligible = false;
        index.invalidate();
        return builder(object, argument);
    }
    if (owner.load() != current_thread) {
        // The stock builders share scratch storage. A foreign builder makes
        // the single-owner indexing contract invalid for the rest of the session.
        foreign_builder.store(true);
        return builder(object, argument);
    }
    if (foreign_builder.load()) {
        if (!reported_foreign_builder) {
            report();
            reported_foreign_builder = true;
        }
        return builder(object, argument);
    }
    if (failed) {
        return builder(object, argument);
    }

    ++builders;
    Scope scope{mode == ShadowEdgeMode::audit ||
        (mode == ShadowEdgeMode::mutate && (audited < 32 || audited_builders < 8 || builders % 32 == 0))};
    active = &scope;
    index.invalidate();
    struct ClearScope {
        ~ClearScope() { active = nullptr; }
    } clear;

    LARGE_INTEGER start{}, end{};
    ULONG64 start_cycles = 0, end_cycles = 0;
    const bool have_cycles = QueryThreadCycleTime(GetCurrentThread(), &start_cycles) != FALSE;
    QueryPerformanceCounter(&start);
    const bool result = builder(object, argument);
    QueryPerformanceCounter(&end);
    elapsed_qpc += end.QuadPart - start.QuadPart;
    if (have_cycles && QueryThreadCycleTime(GetCurrentThread(), &end_cycles)) {
        elapsed_cycles += end_cycles - start_cycles;
    }
    if (scope.pending) {
        // The stock builder's edge count was on its own stack. It is no longer
        // owned by the builder, so the final comparison must be skipped.
        ++discarded;
    }
    if (scope.compared) {
        ++audited_builders;
    }
    if (builders == 1 || builders % 128 == 0 || failed) {
        report();
    }
    return result;
}

bool __cdecl vehicle_probe(void* object, std::uint32_t argument) {
    return run_builder(stock_vehicle, object, argument);
}

bool __cdecl object_probe(void* object, std::uint32_t argument) {
    return run_builder(stock_object, object, argument);
}

bool in_game(std::uintptr_t address, std::size_t size) noexcept {
    MEMORY_BASIC_INFORMATION page{};
    const auto pointer = reinterpret_cast<const void*>(address);
    if (VirtualQuery(pointer, &page, sizeof(page)) != sizeof(page) || page.State != MEM_COMMIT ||
        reinterpret_cast<std::uintptr_t>(page.AllocationBase) != game_base ||
        (page.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
        return false;
    }
    const auto offset = address - reinterpret_cast<std::uintptr_t>(page.BaseAddress);
    return offset < page.RegionSize && size <= page.RegionSize - offset;
}

bool matches(std::uintptr_t address, const auto& bytes) noexcept {
    return in_game(address, bytes.size()) &&
        std::memcmp(reinterpret_cast<const void*>(address), bytes.data(), bytes.size()) == 0;
}

bool trial_path() noexcept {
    wchar_t image[MAX_PATH]{}, expected[MAX_PATH]{};
    const auto size = GetModuleFileNameW(nullptr, image, MAX_PATH);
    const auto expected_size = GetEnvironmentVariableW(L"HYPERION_GTA_EXE", expected, MAX_PATH);
    constexpr wchar_t suffix[] = L"\\POC\\Parallel-GTA-Test\\gta_sa.exe";
    constexpr auto suffix_size = std::size(suffix) - 1;
    return size >= suffix_size && size < MAX_PATH && size == expected_size &&
        _wcsicmp(image, expected) == 0 && _wcsicmp(image + size - suffix_size, suffix) == 0;
}
}

bool add_shadow_edges(HANDLE log, ShadowEdgeMode selected) noexcept {
    constexpr std::array<std::uint8_t, 10> toggle_bytes{0x53,0x0f,0xb7,0x1a,0x55,0x66,0x8b,0x6c,0x24,0x0c};
    constexpr std::array<std::uint8_t, 8> vehicle_bytes{0x64,0xa1,0,0,0,0,0x6a,0xff};
    constexpr std::array<std::uint8_t, 7> object_bytes{0x6a,0xff,0x68,0xd8,0x8b,0x84,0};
    constexpr std::array<std::uint8_t, 22> allocation_bytes{
        0x68,0x00,0x60,0x00,0x00,0xe8,0x3f,0xd6,0x01,0x00,
        0x6a,0x00,0x68,0x00,0x60,0x00,0x00,0xa3,0x70,0xa1,0xc6,0x00
    };
    if (!log || log == INVALID_HANDLE_VALUE || !trial_path() ||
        reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != game_base ||
        !matches(toggle_entry, toggle_bytes) || !matches(vehicle_entry, vehicle_bytes) ||
        !matches(object_entry, object_bytes) || !matches(0x711dd7, allocation_bytes) ||
        !in_game(edge_buffer_slot, sizeof(shadow::Edge*))) {
        return false;
    }
    for (std::size_t i = 0; i < known_returns.size(); ++i) {
        const auto return_address = known_returns[i];
        const auto rel = static_cast<std::uint32_t>(toggle_entry - return_address);
        const std::array signature{std::uint8_t{0xe8}, static_cast<std::uint8_t>(rel),
            static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16),
            static_cast<std::uint8_t>(rel >> 24)};
        if (!matches(return_address - signature.size(), signature) ||
            !matches(return_address, known_continuations[i])) {
            return false;
        }
    }

    output = log;
    mode = selected;
    return MH_CreateHook(reinterpret_cast<void*>(vehicle_entry), reinterpret_cast<void*>(&vehicle_probe),
               reinterpret_cast<void**>(&stock_vehicle)) == MH_OK &&
        MH_CreateHook(reinterpret_cast<void*>(object_entry), reinterpret_cast<void*>(&object_probe),
               reinterpret_cast<void**>(&stock_object)) == MH_OK &&
        MH_CreateHook(reinterpret_cast<void*>(toggle_entry), reinterpret_cast<void*>(&toggle_probe),
               &stock_toggle) == MH_OK;
}

void report_shadow_edges() noexcept {
    if (owner.load() == GetCurrentThreadId()) {
        report();
    }
}
}


