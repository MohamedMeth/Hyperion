#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <MinHook.h>
#include "engine_fingerprint.hpp"
#include "collision_prefetch.hpp"
#include "benchmark_route.hpp"
#include "frame_pacing.hpp"
#include "visibility_probe.hpp"
#include "NativeTextureCopyAdapter.hpp"
#include "ModelTriangleShuffle.hpp"
#include "AnimationRootDecode.hpp"
#include "manual_options.hpp"
#include "shadow_edge_adapter.hpp"
#include "worker_policy.hpp"
#include "worker_capacity.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <vector>
#include <xmmintrin.h>

namespace hyperion::gta {

void log_line(HANDLE log, const char* line) noexcept {
    DWORD written;
    WriteFile(log, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
}

bool readable(const void* address, std::size_t bytes) noexcept {
    if (!address) {
        return false;
    }
    auto cursor = reinterpret_cast<std::uintptr_t>(address);
    while (bytes != 0) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<void*>(cursor), &region, sizeof(region)) ||
            region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD)) {
            return false;
        }
        switch (region.Protect & 0xff) {
        case PAGE_READONLY:
        case PAGE_READWRITE:
        case PAGE_WRITECOPY:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY:
            break;
        default:
            return false;
        }
        const auto base = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        const auto available = region.RegionSize - (cursor - base);
        const auto take = std::min<std::size_t>(bytes, available);
        if (take == bytes) {
            return true;
        }
        if (!take || cursor > UINTPTR_MAX - take) {
            return false;
        }
        bytes -= take;
        cursor += take;
    }
    return true;
}

std::uint16_t x87_control() noexcept {
    std::uint16_t control;
    __asm fnstcw control
    return control;
}

void set_x87_control(std::uint16_t control) noexcept {
    __asm fldcw control
}

WorkerFloatState::WorkerFloatState(std::uint16_t control, unsigned mxcsr)
    : previous(x87_control()), previous_mxcsr(_mm_getcsr()) {
    set_x87_control(control);
    _mm_setcsr(mxcsr & ~0x3fu);
}

WorkerFloatState::~WorkerFloatState() {
    __asm fnclex
    set_x87_control(previous);
    _mm_setcsr(previous_mxcsr);
}

long long ns_between(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
}

}

namespace {
using namespace hyperion::gta;
constexpr std::uintptr_t loop_entry = 0x40f5ab;
void* finish_loop = reinterpret_cast<void*>(0x40f5d9);
void* resume_stock_loop = nullptr;

struct Runtime {
    Runtime(bool apply, int minimum, HANDLE output)
        : parallel(apply), threshold(minimum), log(output) {}

    bool parallel;
    int threshold;
    HANDLE log;
    std::unique_ptr<hyperion::Scheduler> scheduler;
    std::unique_ptr<CollisionPrefetch> prefetch;
    volatile LONG busy = 0;
    bool disabled = false;
    unsigned calls = 0;
    unsigned batches = 0;
    unsigned equal = 0;
    unsigned published = 0;
    unsigned peak = 0;
    int max_count = 0;
};

// Kept for the lifetime of GTA. DLL teardown never waits for worker threads.
Runtime* runtime = nullptr;

bool __cdecl prepare_planes(const CollisionData* data, Plane* destination) noexcept {
    auto& state = *runtime;
    if (InterlockedCompareExchange(&state.busy, 1, 0) != 0) {
        return false;
    }
    struct Release {
        volatile LONG* busy;
        ~Release() { InterlockedExchange(busy, 0); }
    } release{&state.busy};

    if (state.prefetch) {
        return state.prefetch->try_planes(*data, destination);
    }
    const auto count = data->count;
    ++state.calls;
    state.max_count = std::max(state.max_count, static_cast<int>(count));
    if (state.calls <= 8 || state.calls % 1024 == 0) {
        char line[192];
        sprintf_s(line, "calls=%u max_triangles=%d batches=%u equal=%u published=%u peak=%u\n",
            state.calls, state.max_count, state.batches, state.equal, state.published, state.peak);
        log_line(state.log, line);
    }
    if (state.disabled || count < state.threshold || !destination ||
        !readable(data->triangles, count * sizeof(Triangle))) {
        return false;
    }

    const auto control = x87_control();
    const auto mxcsr = _mm_getcsr();
    if ((control & 0x3f) != 0x3f || (mxcsr & 0x1f80) != 0x1f80) {
        return false;
    }

    try {
        const auto started = Clock::now();
        const std::vector<Triangle> triangles(data->triangles, data->triangles + count);
        std::uint16_t largest_index = 0;
        for (const auto& triangle : triangles) {
            largest_index = std::max(largest_index, *std::max_element(
                std::begin(triangle.vertices), std::end(triangle.vertices)));
        }
        const auto vertex_count = static_cast<std::size_t>(largest_index) + 1;
        if (!readable(data->vertices, vertex_count * sizeof(Vertex))) {
            return false;
        }
        const std::vector<Vertex> vertices(data->vertices, data->vertices + vertex_count);
        std::vector<Plane> planes(count);
        std::array<DWORD, 2> worker_ids{};
        std::array<hyperion::Task, 2> tasks;
        for (std::size_t part = 0; part < tasks.size(); ++part) {
            tasks[part].execute = [&, part](std::stop_token stop) {
                WorkerFloatState float_state(control, mxcsr);
                worker_ids[part] = GetCurrentThreadId();
                const auto begin = triangles.size() * part / tasks.size();
                const auto end = triangles.size() * (part + 1) / tasks.size();
                for (auto i = begin; i < end && !stop.stop_requested(); ++i) {
                    set_plane(&planes[i], vertices.data(), &triangles[i]);
                }
            };
        }
        const auto dispatched = Clock::now();
        const auto report = state.scheduler->run(tasks, {}, std::chrono::milliseconds(20));
        const auto finished = Clock::now();
        ++state.batches;
        state.peak = std::max(state.peak, static_cast<unsigned>(report.maximum_concurrency));
        if (report.outcome != hyperion::Outcome::complete || report.finished != tasks.size()) {
            log_line(state.log, "fallback=batch-incomplete\n");
            return false;
        }

        const bool audit = !state.parallel || state.equal < 8 || state.batches % 16 == 0;
        long long serial_ns = 0;
        long long publish_ns = 0;
        int mismatch = -1;
        if (audit) {
            const auto serial_started = Clock::now();
            for (int i = 0; i < count; ++i) {
                set_plane(&destination[i], data->vertices, &data->triangles[i]);
            }
            serial_ns = ns_between(serial_started, Clock::now());
            for (int i = 0; i < count; ++i) {
                if (std::memcmp(destination[i].bytes, planes[i].bytes, plane_fields) != 0) {
                    mismatch = i;
                    state.disabled = true;
                    break;
                }
            }
            if (mismatch < 0) {
                ++state.equal;
            }
        } else {
            const auto publish_started = Clock::now();
            for (int i = 0; i < count; ++i) {
                std::memcpy(destination[i].bytes, planes[i].bytes, plane_fields);
            }
            publish_ns = ns_between(publish_started, Clock::now());
            ++state.published;
        }

        if (state.batches <= 64 || state.batches % 64 == 0 || mismatch >= 0) {
            char line[384];
            sprintf_s(line, "batch=%u triangles=%d vertices=%zu owner=%lu workers=%lu,%lu peak=%zu "
                "snapshot_ns=%lld workers_ns=%lld serial_ns=%lld publish_ns=%lld output=%s mismatch=%d\n",
                state.batches, count, vertex_count, GetCurrentThreadId(), worker_ids[0], worker_ids[1],
                report.maximum_concurrency, ns_between(started, dispatched), ns_between(dispatched, finished),
                serial_ns, publish_ns, audit ? "stock" : "worker", mismatch);
            log_line(state.log, line);
        }
        return true;
    } catch (...) {
        state.disabled = true;
        log_line(state.log, "fallback=exception\n");
        return false;
    }
}

// GTA owns the allocation in EAX and the collision data in ESI at the hook.
__declspec(naked) void after_allocation() {
    __asm {
        pushfd
        pushad
        mov ebx, esp
        sub esp, 528
        and esp, 0fffffff0h
        fxsave [esp]
        mov edi, esp
        push eax
        push esi
        call prepare_planes
        mov esp, edi
        fxrstor [esp]
        mov esp, ebx
        test al, al
        jz stock
        popad
        popfd
        mov [esi+01ch], eax
        jmp dword ptr [finish_loop]
    stock:
        popad
        popfd
        jmp dword ptr [resume_stock_loop]
    }
}

bool matches(std::uintptr_t address, const auto& bytes) {
    const auto* at = reinterpret_cast<const void*>(address);
    return readable(at, bytes.size()) && std::memcmp(at, bytes.data(), bytes.size()) == 0;
}

using LoadCollisionSlot = bool(__cdecl*)(int, std::uint8_t*, int);
using LoadCollisionModel = void(__cdecl*)(std::uint8_t*, unsigned, CollisionModel&, const char*);
LoadCollisionSlot stock_load_slot = nullptr;
std::array<LoadCollisionModel, 3> stock_load_model{};
struct StreamCapture {
    explicit StreamCapture(int slot) : slot(slot) {}
    int slot;
    MeshBatch meshes;
    long long snapshot_ns = 0;
    std::array<StreamCandidate, 4> candidates{};
};
thread_local StreamCapture* stream_capture = nullptr;
constexpr std::array<unsigned, 3> header_sizes{0x4c, 0x58, 0x5c};

bool __cdecl load_collision_slot(int slot, std::uint8_t* buffer, int bytes) {
    if (!runtime->prefetch || stream_capture) {
        return stock_load_slot(slot, buffer, bytes);
    }
    StreamCapture slot_capture(slot);
    struct CaptureScope {
        explicit CaptureScope(StreamCapture& capture) { stream_capture = &capture; }
        ~CaptureScope() { stream_capture = nullptr; }
    };
    const auto start = Clock::now();
    bool loaded;
    {
        CaptureScope capture(slot_capture);
        loaded = stock_load_slot(slot, buffer, bytes);
    }
    if (loaded && runtime->prefetch->policy() == PrefetchPolicy::adaptive) {
        std::sort(slot_capture.candidates.begin(), slot_capture.candidates.end(),
            [](const auto& left, const auto& right) { return left.priority > right.priority; });
        const auto snapshot_started = Clock::now();
        for (const auto& candidate : slot_capture.candidates) {
            if (candidate.priority && candidate.model->data == candidate.data) {
                const auto before = slot_capture.meshes.size();
                try {
                    runtime->prefetch->capture(slot_capture.meshes, *candidate.model, candidate.bytes);
                    if (slot_capture.meshes.size() > before) {
                        slot_capture.meshes.back()->priority = candidate.priority;
                    }
                } catch (...) {
                    log_line(runtime->log, "prefetch fallback=snapshot-allocation\n");
                    break;
                }
            }
        }
        if (!slot_capture.meshes.empty()) {
            slot_capture.snapshot_ns = ns_between(snapshot_started, Clock::now());
        }
    }
    if (loaded && !slot_capture.meshes.empty()) {
        runtime->prefetch->submit(std::move(slot_capture.meshes), slot, ns_between(start, Clock::now()),
            slot_capture.snapshot_ns);
    }
    return loaded;
}

template<std::size_t Variant>
void __cdecl load_collision_model(std::uint8_t* buffer, unsigned bytes, CollisionModel& model, const char* name) {
    stock_load_model[Variant](buffer, bytes, model, name);
    if (stream_capture && bytes > header_sizes[Variant]) {
        try {
            auto& prefetch = *runtime->prefetch;
            const auto payload_bytes = bytes - header_sizes[Variant];
            if (prefetch.policy() != PrefetchPolicy::eager) {
                const auto priority = prefetch.register_asset(model, name, stream_capture->slot);
                if (priority) {
                    auto& candidates = stream_capture->candidates;
                    auto lowest = std::min_element(candidates.begin(), candidates.end(),
                        [](const auto& left, const auto& right) { return left.priority < right.priority; });
                    if (priority > lowest->priority) {
                        *lowest = {model.data, &model, payload_bytes, priority};
                    }
                }
            } else {
                const auto snapshot_started = Clock::now();
                prefetch.capture(stream_capture->meshes, model, payload_bytes);
                stream_capture->snapshot_ns += ns_between(snapshot_started, Clock::now());
            }
        } catch (...) {
            log_line(runtime->log, "prefetch fallback=snapshot-allocation\n");
        }
    }
}

bool add_prefetch_hooks() {
    constexpr std::array<std::uint8_t, 5> slot_bytes{0xe9, 0xcb, 0x0c, 0x15, 0x01};
    constexpr std::array<std::uint8_t, 9> slot_target_bytes{0x8b, 0x0d, 0x60, 0x55, 0x96, 0x00, 0x8b, 0x51, 0x04};
    constexpr std::array<std::uint8_t, 6> v2_bytes{0x83, 0xec, 0x4c, 0x53, 0x56, 0x57};
    constexpr std::array<std::uint8_t, 7> v3_bytes{0x83, 0xec, 0x58, 0x53, 0x55, 0x56, 0x57};
    constexpr std::array<std::uint8_t, 7> v4_bytes{0x83, 0xec, 0x5c, 0x53, 0x55, 0x56, 0x57};
    if (!matches(0x4106d0, slot_bytes) || !matches(0x15613a0, slot_target_bytes) ||
        !matches(0x537ee0, v2_bytes) || !matches(0x537ce0, v3_bytes) || !matches(0x537ae0, v4_bytes)) {
        return false;
    }
    return MH_CreateHook(reinterpret_cast<void*>(0x15613a0), reinterpret_cast<void*>(&load_collision_slot),
            reinterpret_cast<void**>(&stock_load_slot)) == MH_OK &&
        MH_CreateHook(reinterpret_cast<void*>(0x537ee0), reinterpret_cast<void*>(&load_collision_model<0>),
            reinterpret_cast<void**>(&stock_load_model[0])) == MH_OK &&
        MH_CreateHook(reinterpret_cast<void*>(0x537ce0), reinterpret_cast<void*>(&load_collision_model<1>),
            reinterpret_cast<void**>(&stock_load_model[1])) == MH_OK &&
        MH_CreateHook(reinterpret_cast<void*>(0x537ae0), reinterpret_cast<void*>(&load_collision_model<2>),
            reinterpret_cast<void**>(&stock_load_model[2])) == MH_OK;
}

void report_benchmark_phase(const char* phase) {
    if (runtime && runtime->prefetch) {
        runtime->prefetch->report(phase);
    }
    report_frame_pacing(phase);
    report_visibility(phase);
    report_shadow_edges();
}

long launch_integer(const wchar_t* name, long fallback) {
    wchar_t value[16]{};
    const auto count = GetEnvironmentVariableW(name, value, static_cast<DWORD>(std::size(value)));
    if (!count) return fallback;
    if (count >= std::size(value)) return -1;
    long result = 0;
    for (DWORD i = 0; i < count; ++i) {
        if (value[i] < L'0' || value[i] > L'9' || result > 100000) return -1;
        result = result * 10 + value[i] - L'0';
    }
    return result;
}

DWORD WINAPI initialize(void*) {
    wchar_t game[MAX_PATH]{};
    wchar_t expected[MAX_PATH]{};
    wchar_t log_path[MAX_PATH]{};
    wchar_t mode_name[16]{};
    const auto game_size = GetModuleFileNameW(nullptr, game, MAX_PATH);
    const auto expected_size = GetEnvironmentVariableW(L"HYPERION_GTA_EXE", expected, MAX_PATH);
    const auto log_size = GetEnvironmentVariableW(L"HYPERION_GTA_LOG", log_path, MAX_PATH);
    constexpr wchar_t suffix[] = L"\\POC\\Parallel-GTA-Test\\gta_sa.exe";
    const auto suffix_size = std::size(suffix) - 1;
    if (!game_size || game_size >= MAX_PATH || !expected_size || expected_size >= MAX_PATH ||
        _wcsicmp(game, expected) != 0 || game_size < suffix_size ||
        _wcsicmp(game + game_size - suffix_size, suffix) != 0 || !log_size || log_size >= MAX_PATH) {
        return 0;
    }

    const HANDLE log = CreateFileW(log_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        return 0;
    }
    GetEnvironmentVariableW(L"HYPERION_GTA_MODE", mode_name, static_cast<DWORD>(std::size(mode_name)));
    const long threshold = launch_integer(L"HYPERION_GTA_MIN_TRIANGLES", registry::minimumTriangles_default);
    const long wanted_workers = launch_integer(L"HYPERION_GTA_WORKERS", registry::maximumWorkers_default);
    const long minimum_workers = launch_integer(L"HYPERION_GTA_MIN_WORKERS", registry::minimumWorkers_default);
    const long guard = launch_integer(L"HYPERION_GTA_PACING_GUARD", registry::pacingGuard_default);
    const long cache_kib = launch_integer(L"HYPERION_GTA_CACHE_KIB", registry::collisionCacheKiB_default);
    const auto manual = parse_manual_options(mode_name);
    const bool texture_copy = manual && manual->texture_copy();
    const bool texture_format = manual && manual->texture_format();
    const bool model_stream = manual && manual->model_stream();
    const bool animation_pose = manual && manual->animation_pose();
    const bool parallel = std::wcscmp(mode_name, L"parallel") == 0;
    const bool bench_stock = std::wcscmp(mode_name, L"benchstock") == 0;
    const bool bench_train = std::wcscmp(mode_name, L"benchtrain") == 0;
    const bool bench_adaptive = std::wcscmp(mode_name, L"benchadaptive") == 0;
    const bool bench_eager = std::wcscmp(mode_name, L"bencheager") == 0;
    const bool pacing_adaptive = std::wcscmp(mode_name, L"pacingadapt") == 0;
    const bool pacing_play = pacing_adaptive || std::wcscmp(mode_name, L"pacingplay") == 0;
    const bool pacing_wait = (manual && manual->pacing()) || pacing_play || std::wcscmp(mode_name, L"pacingwait") == 0;
    const bool pacing = pacing_wait || std::wcscmp(mode_name, L"pacingspin") == 0;
    const bool visibility_skip = (manual && manual->visibility()) || std::wcscmp(mode_name, L"visskip") == 0;
    const bool visibility = visibility_skip || std::wcscmp(mode_name, L"visobserve") == 0;
    const bool shadow_observe = (manual && manual->stencil() == 1) || std::wcscmp(mode_name, L"shadowobserve") == 0;
    const bool shadow_audit = (manual && manual->stencil() == 2) || std::wcscmp(mode_name, L"shadowaudit") == 0;
    const bool shadow_index = (manual && manual->stencil() == 3) || std::wcscmp(mode_name, L"shadowindex") == 0;
    const bool stencil = shadow_observe || shadow_audit || shadow_index;
    const auto stencil_mode = shadow_index ? ShadowEdgeMode::mutate :
        shadow_audit ? ShadowEdgeMode::audit : ShadowEdgeMode::observe;
    const bool stock_collision = manual ? !manual->collision() : bench_stock || (pacing && !pacing_adaptive) || visibility || stencil;
    const bool adaptive = (manual && manual->adaptive()) || pacing_adaptive || bench_adaptive || std::wcscmp(mode_name, L"adaptive") == 0;
    const bool bench = !manual && ((stock_collision && !pacing_play) || bench_train || bench_adaptive || bench_eager);
    const bool prefetch_publish = (manual && manual->collision()) || std::wcscmp(mode_name, L"prefetch") == 0 || adaptive || bench_eager;
    const bool prefetch = prefetch_publish || bench_train || std::wcscmp(mode_name, L"prefetchshadow") == 0;
    if ((!parallel && !prefetch && !stock_collision && std::wcscmp(mode_name, L"shadow") != 0) ||
        threshold < registry::minimumTriangles_min || threshold > (manual ? registry::minimumTriangles_max : 32767) ||
        wanted_workers < registry::maximumWorkers_min || wanted_workers > registry::maximumWorkers_max ||
        minimum_workers < registry::minimumWorkers_min || minimum_workers > registry::minimumWorkers_max ||
        guard < registry::pacingGuard_min || guard > registry::pacingGuard_max ||
        cache_kib < registry::collisionCacheKiB_min || cache_kib > registry::collisionCacheKiB_max ||
        (wanted_workers == static_cast<long>(maximum_collision_workers) && (!manual || !adaptive)) ||
        (manual && !adaptive && minimum_workers != registry::minimumWorkers_default)) {
        log_line(log, "inactive=invalid-launch-options\n");
        CloseHandle(log);
        return 0;
    }

    constexpr std::array<std::uint8_t, 24> expected_loop{
        0x66, 0x39, 0x7e, 0x04, 0x89, 0x46, 0x1c, 0x7e, 0x25, 0x53, 0x33, 0xdb,
        0x8b, 0x4e, 0x18, 0x8b, 0x46, 0x14, 0x8d, 0x14, 0xf9, 0x8b, 0x4e, 0x1c};
    constexpr std::array<std::uint8_t, 24> expected_tail{
        0x52, 0x50, 0x03, 0xcb, 0xe8, 0x94, 0x20, 0x00, 0x00, 0x0f, 0xbf, 0x4e,
        0x04, 0x47, 0x83, 0xc3, 0x0a, 0x3b, 0xf9, 0x7c, 0xdf, 0x5b, 0x5f, 0x5e};
    constexpr std::array<std::uint8_t, 15> expected_kernel{
        0x83, 0xec, 0x3c, 0x8b, 0x54, 0x24, 0x40, 0x53, 0x56, 0x8b, 0xf1, 0x8b, 0x4c,
        0x24, 0x4c};

    if (reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != 0x400000 ||
        !matches(loop_entry, expected_loop) || !matches(0x40f5c3, expected_tail) ||
        !matches(set_plane_entry, expected_kernel)) {
        log_line(log, "inactive=unsupported-image\n");
        CloseHandle(log);
        return 0;
    }
    if (manual) {
        try {
            if (!verified_disk_fingerprint(game)) {
                log_line(log, "inactive=engine-fingerprint-mismatch\n");
                CloseHandle(log);
                return 0;
            }
        } catch (...) {
            log_line(log, "inactive=engine-fingerprint-unavailable\n");
            CloseHandle(log);
            return 0;
        }
    }
    std::unique_ptr<Runtime> state;
    unsigned worker_count = 0;
    try {
        state = std::make_unique<Runtime>(parallel, static_cast<int>(threshold), log);
        if (!stock_collision) {
            const auto capacity = query_worker_capacity();
            const auto requested = static_cast<unsigned>(wanted_workers);
            worker_count = collision_workers(requested, capacity.physical_cores, capacity.eligible_logical,
                manual && adaptive && capacity.status == WorkerCapacityStatus::verified && capacity.system_groups == 1);
            char line[256];
            sprintf_s(line, "worker_policy requested=%u selected=%u physical_cores=%zu eligible_logical=%u "
                "hybrid=%u group=%u system_groups=%u capacity=%s\n", requested, worker_count, capacity.physical_cores,
                capacity.eligible_logical, capacity.heterogeneous ? 1u : 0u, capacity.group,
                capacity.system_groups, capacity_status(capacity.status));
            log_line(log, line);
            if (manual && (requested > worker_count ||
                (adaptive && static_cast<unsigned>(minimum_workers) > worker_count))) {
                log_line(log, "inactive=requested-worker-budget-unavailable\n");
                CloseHandle(log);
                return 0;
            }
            state->scheduler = std::make_unique<hyperion::Scheduler>(worker_count);
        }
        if (prefetch) {
            const auto policy = bench_train ? PrefetchPolicy::observe :
                adaptive ? PrefetchPolicy::adaptive : PrefetchPolicy::eager;
            state->prefetch = std::make_unique<CollisionPrefetch>(
                *state->scheduler, log, state->threshold, prefetch_publish, policy, worker_count,
                static_cast<unsigned>(minimum_workers), static_cast<unsigned>(cache_kib));
        }
    } catch (...) {
        log_line(log, "inactive=scheduler-initialization\n");
        CloseHandle(log);
        return 0;
    }

    auto* const target = reinterpret_cast<void*>(loop_entry);
    if (MH_Initialize() == MH_OK) {
        const auto check = [log](const char* name, bool installed) {
            if (!installed) {
                char detail[128];
                sprintf_s(detail, "hook assembly failed at %s\n", name);
                log_line(log, detail);
            }
            return installed;
        };
        if (check("collision loop", stock_collision ||
                MH_CreateHook(target, reinterpret_cast<void*>(&after_allocation), &resume_stock_loop) == MH_OK) &&
            check("prefetch loader", !prefetch || add_prefetch_hooks()) &&
            check("benchmark driver", !bench || add_benchmark_route(log, report_benchmark_phase)) &&
            check("pacing", !pacing || add_frame_pacing(log, pacing_wait, static_cast<unsigned>(guard), !visibility)) &&
            check("visibility", !visibility || add_visibility_probe(log, visibility_skip, visibility_skip)) &&
            check("stencil", !stencil || add_shadow_edges(log, stencil_mode)) &&
            check("texture modules", (!texture_copy && !texture_format) ||
                hyperion::gta::add_texture_copy(log, texture_copy, texture_format)) &&
            check("model triangles", !model_stream || hyperion::gta::add_model_triangle_shuffle()) &&
            check("root keyframes", !animation_pose || hyperion::gta::add_animation_root_decode())) {
            runtime = state.get();
            if (MH_EnableHook(MH_ALL_HOOKS) == MH_OK) {
                state.release();
                char line[128];
                sprintf_s(line, "active mode=%ls threshold=%ld worker_count=%u\n", mode_name, threshold,
                    worker_count);
                char flags[192];
                sprintf_s(flags, "modules pacing=%u collision=%u adaptive=%u visibility=%u stencil=%u texture_copy=%u "
                    "texture_format=%u model_stream=%u animation_pose=%u route_driver=%u\n",
                    pacing ? 1u : 0u, prefetch ? 1u : 0u, adaptive ? 1u : 0u, visibility ? 1u : 0u,
                    stencil ? static_cast<unsigned>(stencil_mode) + 1u : 0u, texture_copy ? 1u : 0u,
                    texture_format ? 1u : 0u, model_stream ? 1u : 0u, animation_pose ? 1u : 0u, bench ? 1u : 0u);
                log_line(log, flags);
                log_line(log, line);
                return 0;
            }
            MH_DisableHook(MH_ALL_HOOKS);
            runtime = nullptr;
        }
        MH_Uninitialize();
    }
    log_line(log, "inactive=hook-installation\n");
    CloseHandle(log);
    return 0;
}
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        const auto thread = CreateThread(nullptr, 0, initialize, nullptr, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
        }
    }
    return TRUE;
}





