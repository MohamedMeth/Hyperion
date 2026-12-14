#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "collision_prefetch.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <xmmintrin.h>

namespace hyperion::gta {
namespace {
constexpr std::size_t max_payload_bytes = 16 * 1024 * 1024;

bool within(std::uintptr_t base, std::size_t span, const void* ptr, std::size_t size) {
    const auto at = reinterpret_cast<std::uintptr_t>(ptr);
    return at >= base && size <= span && at - base <= span - size;
}

std::size_t cache_slot(std::uintptr_t key, std::size_t size) {
    key >>= 4;
    key *= 0x9e3779b1u;
    return (key ^ (key >> 16)) % size;
}
}

CollisionPrefetch::CollisionPrefetch(Scheduler& scheduler, HANDLE log, int threshold, bool publish,
    PrefetchPolicy policy, unsigned workers, unsigned minimum_workers, unsigned cache_budget_kib)
    : scheduler_(scheduler), log_(log), threshold_(threshold), publish_(publish), policy_(policy),
      budget_(minimum_workers, workers), cache_budget_bytes_(collision_cache_bytes(cache_budget_kib)) {
    if (policy_ == PrefetchPolicy::adaptive) {
        wchar_t path[MAX_PATH]{};
        const auto length = GetEnvironmentVariableW(L"HYPERION_GTA_DEMAND", path, MAX_PATH);
        FILE* file = nullptr;
        if (length && length < MAX_PATH && _wfopen_s(&file, path, L"rt") == 0) {
            unsigned id, count;
            const std::unique_ptr<FILE, decltype(&fclose)> owned_file(file, fclose);
            for (unsigned row = 0; row < 512 && fscanf_s(owned_file.get(), "%u %u", &id, &count) == 2; ++row) {
                demand_.insert_or_assign(id, std::clamp(count, 1u, 16u));
            }
        }
        char line[120];
        sprintf_s(line, "adaptive trained_assets=%zu\n", demand_.size());
        log_line(log_, line);
    }
    if (policy_ != PrefetchPolicy::observe) {
        coordinator_ = std::jthread([this](std::stop_token stop) { run(stop); });
    }
}

unsigned CollisionPrefetch::register_asset(const CollisionModel& model, const char* name, int slot) {
    const auto* data = model.data;
    if (!name || !data || !(model.flags & 2) || data->count < threshold_ ||
        static_cast<std::size_t>(data->count) > max_snapshot_triangles) {
        return 0;
    }
    const auto started = Clock::now();
    unsigned id = 2166136261u ^ static_cast<unsigned>(slot);
    for (std::size_t i = 0; i < 22 && name[i]; ++i) {
        id = (id ^ static_cast<unsigned char>(name[i])) * 16777619u;
    }
    unsigned score = 0;
    {
        std::unique_lock lock(demand_lock_, std::try_to_lock);
        if (lock) {
            const auto index = cache_slot(reinterpret_cast<std::uintptr_t>(data), assets_.size());
            assets_[index] = {data, data->vertices, data->triangles, id};
            ++registered_;
            if (policy_ == PrefetchPolicy::adaptive) {
                if (const auto prior = demand_.find(id); prior != demand_.end()) {
                    score = prior->second * static_cast<unsigned>(data->count);
                }
            }
        }
    }
    decision_ns_.fetch_add(ns_between(started, Clock::now()));
    return score;
}

void CollisionPrefetch::observe(const CollisionData& data) noexcept {
    const auto started = Clock::now();
    unsigned id = 0;
    try {
        std::unique_lock lock(demand_lock_, std::try_to_lock);
        if (lock) {
            const auto index = cache_slot(reinterpret_cast<std::uintptr_t>(&data), assets_.size());
            const auto& asset = assets_[index];
            if (asset.data == &data && asset.vertices == data.vertices && asset.triangles == data.triangles) {
                id = asset.id;
                if (demand_.size() < 4096) {
                    auto& count = demand_[id];
                    count = std::min(16u, count + 1);
                }
            }
        }
    } catch (...) {
        return;
    }
    decision_ns_.fetch_add(ns_between(started, Clock::now()));
    if (id && policy_ == PrefetchPolicy::observe) {
        char line[120];
        sprintf_s(line, "demand asset=%u triangles=%d\n", id, data.count);
        log_line(log_, line);
    }
}

void CollisionPrefetch::report(const char* phase) noexcept {
    unsigned long long worker_cpu_100ns = 0;
    const auto ticks = [](FILETIME time) {
        return (static_cast<unsigned long long>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    for (const auto& worker : worker_ids_) {
        const auto id = worker.load();
        const auto handle = id ? OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, id) : nullptr;
        if (handle) {
            FILETIME created, exited, kernel, user;
            if (GetThreadTimes(handle, &created, &exited, &kernel, &user)) {
                worker_cpu_100ns += ticks(kernel) + ticks(user);
            }
            CloseHandle(handle);
        }
    }
    char line[700];
    sprintf_s(line, "policy phase=%s requests=%u hits=%u misses=%u unique_hits=%u audited=%u "
        "published=%u registered=%u selected=%u prepared=%u bytes=%u capture_ns=%lld decision_ns=%lld "
        "worker_cycles=%lld worker_cpu_100ns=%llu one_worker=%u two_workers=%u three_workers=%u dropped=%u lookup_ns=%llu publish_ns=%llu expired=%u "
        "memory_skipped=%u cpu_skipped=%u thermal_skipped=%u cache_evicted=%u cache_limit=%u\n",
        phase, requests_, hits_, requests_ - hits_, unique_hits_, equal_, published_,
        registered_.load(), selected_.load(), prepared_.load(), ready_bytes_.load(), captured_ns_.load(),
        decision_ns_.load(), worker_cycles_.load(), worker_cpu_100ns, one_worker_.load(), two_workers_.load(), three_workers_.load(),
        rejected_.load(), lookup_ns_, publish_ns_, expired_.load(),
        memory_skipped_.load(), cpu_skipped_.load(), thermal_skipped_.load(), cache_evicted_.load(), cache_budget_bytes_);
    log_line(log_, line);
}

void CollisionPrefetch::capture(MeshBatch& batch, const CollisionModel& model, std::size_t payload_bytes) {
    if (thermal_paused_.load(std::memory_order_relaxed)) {
        ++thermal_skipped_;
        return;
    }
    const auto* data = model.data;
    if (memory_pressure_.load(std::memory_order_relaxed)) {
        ++memory_skipped_;
        return;
    }
    if (batch.size() >= max_snapshot_meshes_per_slot || !(model.flags & 2) || !data || payload_bytes > max_payload_bytes ||
        data->count < threshold_ || static_cast<std::size_t>(data->count) > max_snapshot_triangles ||
        data->planes) {
        return;
    }

    const auto count = static_cast<std::size_t>(data->count);
    const auto base = reinterpret_cast<std::uintptr_t>(data) + 0x30;
    // The stock loader just allocated this model as one contiguous block.
    if (!within(base, payload_bytes, data->triangles, count * sizeof(Triangle))) {
        return;
    }
    std::uint16_t last_index = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& indices = data->triangles[i].vertices;
        last_index = std::max(last_index, *std::max_element(std::begin(indices), std::end(indices)));
    }
    const auto vertex_count = static_cast<std::size_t>(last_index) + 1;
    if (vertex_count > max_snapshot_vertices ||
        !within(base, payload_bytes, data->vertices, vertex_count * sizeof(Vertex))) {
        return;
    }

    const auto cw = x87_control();
    const auto mxcsr = _mm_getcsr() & ~0x3fu;
    if ((cw & 0x3f) != 0x3f || (mxcsr & 0x1f80) != 0x1f80) {
        return;
    }
    batch.push_back(PrefetchedMesh::capture(reinterpret_cast<std::uintptr_t>(data), cw, mxcsr,
        {data->vertices, vertex_count}, {data->triangles, count}));
}

void CollisionPrefetch::submit(MeshBatch batch, int slot, long long load_ns, long long capture_ns) noexcept {
    if (batch.empty()) {
        return;
    }
    const auto count = batch.size();
    selected_.fetch_add(static_cast<unsigned>(count));
    captured_ns_.fetch_add(capture_ns);
    MeshBatch displaced;
    const auto enqueued_at = Clock::now();
    {
        std::unique_lock lock(pending_lock_, std::try_to_lock);
        if (!lock) {
            ++rejected_;
            return;
        }
        if (!pending_.empty()) {
            ++rejected_;
            const auto old_enough = expired_collision_batch(policy_ == PrefetchPolicy::adaptive,
                enqueued_at - pending_since_);
            if (!old_enough && (policy_ != PrefetchPolicy::adaptive || batch.front()->priority <= pending_.front()->priority)) {
                return;
            }
            if (old_enough) {
                ++expired_;
            }
            displaced.swap(pending_);
        }
        pending_ = std::move(batch);
        pending_slot_ = slot;
        pending_since_ = enqueued_at;
    }
    arrived_.notify_one();
    if (policy_ == PrefetchPolicy::adaptive) {
        return;
    }
    char line[144];
    sprintf_s(line, "prefetch submit slot=%d meshes=%zu load_ns=%lld capture_ns=%lld\n", slot, count, load_ns, capture_ns);
    log_line(log_, line);
}

void CollisionPrefetch::clear_cache() noexcept {
    decltype(cache_) retired;
    {
        std::lock_guard lock(cache_lock_);
        retired.swap(cache_);
        ready_bytes_.store(0);
    }
    for (const auto& mesh : retired) {
        if (mesh) {
            ++cache_evicted_;
        }
    }
}

void CollisionPrefetch::sample_pressure(Clock::time_point now, const ThermalZoneCounter& thermal) noexcept {
    if (pressure_sampled_ != Clock::time_point{} && now - pressure_sampled_ < std::chrono::milliseconds(500)) {
        return;
    }
    pressure_sampled_ = now;
    if (policy_ == PrefetchPolicy::adaptive && (thermal_sampled_ == Clock::time_point{} ||
            now - thermal_sampled_ >= std::chrono::seconds(2))) {
        thermal_sampled_ = now;
        const auto state = thermal_window_.observe(thermal.read());
        if (state != thermal_state_) {
            thermal_state_ = state;
            thermal_paused_.store(state == ThermalState::throttled, std::memory_order_relaxed);
            log_line(log_, state == ThermalState::throttled ? "prefetch_pressure thermal_zone=throttled\n" :
                state == ThermalState::normal ? "prefetch_pressure thermal_zone=normal\n" :
                "prefetch_pressure thermal_zone=unavailable\n");
        }
    }
    BOOL low = FALSE;
    if (low_memory_notification_ && QueryMemoryResourceNotification(low_memory_notification_, &low)) {
        const bool changed = memory_pressure_.exchange(low != FALSE) != (low != FALSE);
        if (changed) {
            log_line(log_, low ? "prefetch_pressure memory=low\n" : "prefetch_pressure memory=recovered\n");
            if (low) {
                clear_cache();
            }
        }
    }

    FILETIME idle{}, kernel{}, user{};
    if (policy_ != PrefetchPolicy::adaptive || GetActiveProcessorGroupCount() != 1 ||
        !GetSystemTimes(&idle, &kernel, &user)) {
        if (cpu_contended_) {
            log_line(log_, "prefetch_pressure cpu=unavailable\n");
        }
        have_previous_cpu_ = false;
        cpu_has_headroom_ = false;
        cpu_contended_ = cpu_window_.observe(-1);
        return;
    }
    const auto ticks = [](FILETIME value) {
        return (static_cast<std::uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime;
    };
    const CpuTicks current{ticks(idle), ticks(kernel), ticks(user)};
    if (have_previous_cpu_) {
        const int busy = busy_percent(previous_cpu_, current);
        cpu_has_headroom_ = busy >= 0 && busy <= 75;
        const bool contended = cpu_window_.observe(busy);
        if (contended != cpu_contended_) {
            char line[128];
            sprintf_s(line, "prefetch_pressure cpu=%s busy_pct=%d\n", contended ? "high" : "normal", busy);
            log_line(log_, line);
        }
        cpu_contended_ = contended;
    }
    previous_cpu_ = current;
    have_previous_cpu_ = true;
}

void CollisionPrefetch::run(std::stop_token stop) noexcept {
    ThermalZoneCounter thermal(policy_ == PrefetchPolicy::adaptive);
    low_memory_notification_ = CreateMemoryResourceNotification(LowMemoryResourceNotification);
    const auto close = [](void* handle) { CloseHandle(handle); };
    const std::unique_ptr<void, decltype(close)> notification(low_memory_notification_, close);
    char capabilities[128];
    sprintf_s(capabilities, "prefetch_resources memory_signal=%u cpu_signal=%u cache_kib=%u\n",
        low_memory_notification_ ? 1u : 0u, GetActiveProcessorGroupCount() == 1 ? 1u : 0u,
        cache_budget_bytes_ / 1024);
    log_line(log_, capabilities);
    while (!stop.stop_requested()) {
        sample_pressure(Clock::now(), thermal);
        MeshBatch batch;
        int slot;
        Clock::time_point queued;
        {
            std::unique_lock lock(pending_lock_);
            if (!arrived_.wait_for(lock, stop, std::chrono::milliseconds(500), [this] { return !pending_.empty(); })) {
                continue;
            }
            batch.swap(pending_);
            slot = pending_slot_;
            queued = pending_since_;
        }
        const auto now = Clock::now();
        sample_pressure(now, thermal);
        if (memory_pressure_.load(std::memory_order_relaxed)) {
            ++memory_skipped_;
            continue;
        }
        if (thermal_state_ == ThermalState::throttled) {
            ++thermal_skipped_;
            continue;
        }
        const auto queue_age = now - queued;
        if (expired_collision_batch(policy_ == PrefetchPolicy::adaptive, queue_age)) {
            ++expired_;
            continue;
        }
        try {
            prepare(batch, slot, queue_age, stop, thermal);
        } catch (...) {
            log_line(log_, "prefetch fallback=worker-exception\n");
        }
    }
}

void CollisionPrefetch::prepare(MeshBatch& batch, int slot, Clock::duration queue_age, std::stop_token stop,
    const ThermalZoneCounter& thermal) {
    if (stop.stop_requested()) {
        return;
    }
    const auto started = Clock::now();
    std::array<std::size_t, max_snapshot_meshes_per_slot + 1> starts;
    starts[0] = 0;
    for (std::size_t i = 0; i < batch.size(); ++i) {
        starts[i + 1] = starts[i] + batch[i]->triangles.size();
    }
    const auto total_triangles = starts[batch.size()];

    const auto width = budget_.choose(policy_ == PrefetchPolicy::adaptive, total_triangles, queue_age,
        cpu_contended_, cpu_has_headroom_);
    if (!width) {
        ++cpu_skipped_;
        return;
    }
    if (width == 1) {
        ++one_worker_;
    } else if (width == 2) {
        ++two_workers_;
    } else {
        ++three_workers_;
    }
    std::array<hyperion::Task, maximum_collision_workers> tasks;
    std::array<DWORD, maximum_collision_workers> workers{};
    for (std::size_t part = 0; part < width; ++part) {
        tasks[part].execute = [&, part](std::stop_token token) {
            workers[part] = GetCurrentThreadId();
            for (auto& worker_id : worker_ids_) {
                DWORD empty = 0;
                if (worker_id.compare_exchange_strong(empty, workers[part]) || empty == workers[part]) {
                    break;
                }
            }
            if (policy_ == PrefetchPolicy::adaptive) {
                thread_local const bool lowered = SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL) != FALSE;
                (void)lowered;
            }
            ULONG64 start_cycles = 0;
            const bool with_cycles = QueryThreadCycleTime(GetCurrentThread(), &start_cycles) != FALSE;
            const auto begin = total_triangles * part / width;
            const auto end = total_triangles * (part + 1) / width;
            for (std::size_t i = 0; i < batch.size() && !token.stop_requested(); ++i) {
                const auto first = std::max(starts[i], begin);
                const auto last = std::min(starts[i + 1], end);
                if (first >= last) {
                    continue;
                }
                auto& mesh = *batch[i];
                WorkerFloatState float_state(mesh.x87, mesh.mxcsr);
                for (auto t = first - starts[i]; t < last - starts[i]; ++t) {
                    if ((t % 32 == 0) && token.stop_requested()) {
                        break;
                    }
                    set_plane(&mesh.planes()[t], mesh.vertices.data(), &mesh.triangles[t]);
                }
            }
            ULONG64 end_cycles;
            if (with_cycles && QueryThreadCycleTime(GetCurrentThread(), &end_cycles)) {
                worker_cycles_.fetch_add(static_cast<long long>(end_cycles - start_cycles));
            }
        };
    }

    const auto report = scheduler_.run(std::span(tasks.data(), width), stop, std::chrono::milliseconds(30));
    if (report.outcome != Outcome::complete || stop.stop_requested()) {
        log_line(log_, "prefetch fallback=batch-incomplete\n");
        return;
    }

    const auto ready = Clock::now();
    sample_pressure(ready, thermal);
    if (memory_pressure_.load(std::memory_order_relaxed)) {
        ++memory_skipped_;
        return;
    }
    std::array<std::shared_ptr<const PrefetchedMesh>,
        std::tuple_size_v<decltype(cache_)> + max_snapshot_meshes_per_slot> retired;
    std::size_t retired_count = 0;
    for (auto& mesh : batch) {
        mesh->ready = ready;
        const auto slot_index = cache_slot(mesh->key, cache_.size());
        const auto mesh_bytes = mesh->allocation_bytes;
        if (mesh_bytes > cache_budget_bytes_) {
            continue;
        }
        std::lock_guard lock(cache_lock_);
        auto total = ready_bytes_.load();
        const auto evict = [&](std::size_t index) {
            if (auto& cached = cache_[index]; cached) {
                total -= cached->allocation_bytes;
                cached.swap(retired[retired_count++]);
                ++cache_evicted_;
            }
        };
        evict(slot_index);
        while (!fits_collision_cache(total, mesh_bytes, cache_budget_bytes_)) {
            evict(next_eviction_);
            next_eviction_ = (next_eviction_ + 1) % cache_.size();
        }
        cache_[slot_index] = mesh;
        ready_bytes_.store(total + mesh_bytes);
    }
    prepared_.fetch_add(static_cast<unsigned>(batch.size()));
    ++batches_;
    if (policy_ == PrefetchPolicy::adaptive && batches_ != 1 && batches_ % 16 != 0) {
        return;
    }
    char line[260];
    sprintf_s(line, "prefetch finished batch=%u slot=%d meshes=%zu triangles=%zu peak=%zu "
        "workers=%lu,%lu,%lu work_ns=%lld dropped_slots=%u\n",
        batches_, slot, batch.size(), total_triangles, report.maximum_concurrency,
        workers[0], workers[1], workers[2], ns_between(started, ready), rejected_.load());
    log_line(log_, line);
    if (policy_ == PrefetchPolicy::adaptive) {
        char budget_line[128];
        sprintf_s(budget_line, "adaptive_budget batch=%u task_limit=%u queue_age_ns=%lld\n",
            batches_, width, std::chrono::duration_cast<std::chrono::nanoseconds>(queue_age).count());
        log_line(log_, budget_line);
    }
}

bool CollisionPrefetch::try_planes(const CollisionData& data, Plane* destination) noexcept {
    if (disabled_ || !destination || data.count < threshold_ || memory_pressure_.load(std::memory_order_relaxed)) {
        return false;
    }
    // Runtime::busy serializes callback state. Keep measurement on the first owner thread.
    const auto thread = std::this_thread::get_id();
    if (owner_ == std::thread::id{}) {
        owner_ = thread;
    }
    if (owner_ != thread) {
        return false;
    }

    ++requests_;
    if (policy_ == PrefetchPolicy::adaptive && (requests_ == 1 || requests_ % 16 == 0)) report("live");
    if (policy_ != PrefetchPolicy::eager) {
        observe(data);
        if (policy_ == PrefetchPolicy::observe) {
            return false;
        }
    }
    if (policy_ == PrefetchPolicy::eager && (requests_ <= 4 || requests_ % 32 == 0)) {
        char line[144];
        sprintf_s(line, "prefetch requests=%u hits=%u equal=%u published=%u\n", requests_, hits_, equal_, published_);
        log_line(log_, line);
    }

    const auto started = Clock::now();
    struct RecordLookup {
        unsigned long long& total;
        Clock::time_point started;
        ~RecordLookup() {
            if (started != Clock::time_point{}) {
                total += ns_between(started, Clock::now());
            }
        }
    } count_lookup{lookup_ns_, started};
    const auto key = reinterpret_cast<std::uintptr_t>(&data);
    std::shared_ptr<const PrefetchedMesh> mesh;
    {
        std::unique_lock lock(cache_lock_, std::try_to_lock);
        if (!lock) {
            return false;
        }
        const auto& candidate = cache_[cache_slot(key, cache_.size())];
        if (candidate && candidate->key == key) {
            mesh = candidate;
        }
    }
    if (!mesh || mesh->triangles.size() != static_cast<std::size_t>(data.count) ||
        mesh->x87 != x87_control() || mesh->mxcsr != (_mm_getcsr() & ~0x3fu)) {
        return false;
    }

    const auto triangle_bytes = mesh->triangles.size() * sizeof(Triangle);
    const auto vertex_bytes = mesh->vertices.size() * sizeof(Vertex);
    // The stock loop would read all triangles and every referenced vertex. First
    // prove the current indices describe the same span as the captured mesh.
    if (!data.triangles || !data.vertices ||
        std::memcmp(data.triangles, mesh->triangles.data(), triangle_bytes) != 0 ||
        std::memcmp(data.vertices, mesh->vertices.data(), vertex_bytes) != 0) {
        return false;
    }

    ++hits_;
    if (!mesh->used) {
        mesh->used = true;
        ++unique_hits_;
    }
    const auto validated = Clock::now();
    lookup_ns_ += ns_between(started, validated);
    count_lookup.started = {};
    const bool audit = !publish_ || equal_ < 8 || hits_ % 16 == 0;
    long long serial_ns = 0;
    long long publish_ns = 0;
    int mismatch = -1;
    if (audit) {
        for (int i = 0; i < data.count; ++i) {
            set_plane(&destination[i], data.vertices, &data.triangles[i]);
        }
        serial_ns = ns_between(validated, Clock::now());
        for (int i = 0; i < data.count; ++i) {
            if (std::memcmp(destination[i].bytes, mesh->planes()[i].bytes, plane_fields) != 0) {
                mismatch = i;
                disabled_ = true;
                break;
            }
        }
        if (mismatch < 0) {
            ++equal_;
        }
    } else {
        for (int i = 0; i < data.count; ++i) {
            std::memcpy(destination[i].bytes, mesh->planes()[i].bytes, plane_fields);
        }
        publish_ns = ns_between(validated, Clock::now());
        publish_ns_ += publish_ns;
        ++published_;
        if (policy_ == PrefetchPolicy::adaptive && (published_ == 1 || published_ % 16 == 0)) {
            report("published");
        }
    }

    if ((policy_ == PrefetchPolicy::eager && (hits_ <= 64 || hits_ % 32 == 0)) || mismatch >= 0) {
        char line[300];
        sprintf_s(line, "prefetch hit=%u request=%u triangles=%d lead_ns=%lld lookup_ns=%lld "
            "serial_ns=%lld publish_ns=%lld output=%s mismatch=%d\n",
            hits_, requests_, data.count, ns_between(mesh->ready, started), ns_between(started, validated),
            serial_ns, publish_ns, audit ? "stock" : "worker", mismatch);
        log_line(log_, line);
    }
    return true;
}
}


