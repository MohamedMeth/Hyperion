#pragma once
#include "collision_snapshot.hpp"
#include "thermal_pressure.hpp"
#include "worker_policy.hpp"
#include <hyperion/scheduler.hpp>
#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace hyperion::gta {
using MeshBatch = std::vector<std::shared_ptr<PrefetchedMesh>>;

enum class PrefetchPolicy { eager, observe, adaptive };

struct StreamCandidate {
    const CollisionData* data = nullptr;
    const CollisionModel* model = nullptr;
    std::size_t bytes = 0;
    unsigned priority = 0;
};

class CollisionPrefetch {
public:
    CollisionPrefetch(Scheduler& scheduler, HANDLE log, int threshold, bool publish,
        PrefetchPolicy policy, unsigned workers, unsigned minimum_workers = 1, unsigned cache_budget_kib = 8192);
    PrefetchPolicy policy() const noexcept { return policy_; }
    unsigned register_asset(const CollisionModel& model, const char* name, int slot);
    void capture(MeshBatch& batch, const CollisionModel& model, std::size_t payload_bytes);
    void submit(MeshBatch batch, int slot, long long load_ns, long long capture_ns) noexcept;
    bool try_planes(const CollisionData& mesh, Plane* destination) noexcept;
    void report(const char* phase) noexcept;

private:
    struct Asset {
        const CollisionData* data = nullptr;
        const Vertex* vertices = nullptr;
        const Triangle* triangles = nullptr;
        unsigned id = 0;
    };
    void observe(const CollisionData& data) noexcept;
    void run(std::stop_token stop) noexcept;
    void prepare(MeshBatch& batch, int slot, Clock::duration queue_age, std::stop_token stop,
        const ThermalZoneCounter& thermal);
    void sample_pressure(Clock::time_point now, const ThermalZoneCounter& thermal) noexcept;
    void clear_cache() noexcept;

    Scheduler& scheduler_;
    HANDLE log_;
    int threshold_;
    bool publish_;
    PrefetchPolicy policy_;
    AdaptiveWorkerBudget budget_;
    unsigned cache_budget_bytes_;
    HANDLE low_memory_notification_ = nullptr;
    Clock::time_point pressure_sampled_{};
    Clock::time_point thermal_sampled_{};
    ThermalPressureWindow thermal_window_;
    ThermalState thermal_state_ = ThermalState::unavailable;
    CpuTicks previous_cpu_{};
    CpuPressureWindow cpu_window_;
    bool have_previous_cpu_ = false;
    bool cpu_contended_ = false;
    bool cpu_has_headroom_ = false;
    std::atomic<bool> memory_pressure_{false};
    std::atomic<bool> thermal_paused_{false};
    std::atomic<unsigned> memory_skipped_{0}, cpu_skipped_{0}, cache_evicted_{0};
    std::atomic<unsigned> thermal_skipped_{0};
    std::mutex demand_lock_;
    std::array<Asset, 16384> assets_{};
    std::unordered_map<unsigned, unsigned> demand_;
    unsigned unique_hits_ = 0;
    unsigned long long lookup_ns_ = 0;
    unsigned long long publish_ns_ = 0;
    std::atomic<unsigned> registered_{0};
    std::atomic<unsigned> selected_{0};
    std::atomic<long long> captured_ns_{0};
    std::atomic<long long> decision_ns_{0};
    std::atomic<long long> worker_cycles_{0};
    std::array<std::atomic<DWORD>, maximum_collision_workers> worker_ids_{};
    std::atomic<unsigned> prepared_{0};
    std::atomic<unsigned> ready_bytes_{0};
    std::atomic<unsigned> one_worker_{0};
    std::atomic<unsigned> two_workers_{0};
    std::atomic<unsigned> three_workers_{0};
    std::mutex pending_lock_;
    std::condition_variable_any arrived_;
    MeshBatch pending_;
    int pending_slot_ = 0;
    Clock::time_point pending_since_{};
    std::mutex cache_lock_;
    std::array<std::shared_ptr<const PrefetchedMesh>, 1024> cache_{};
    std::size_t next_eviction_ = 0;
    std::atomic<unsigned> rejected_{0};
    std::atomic<unsigned> expired_{0};
    unsigned batches_ = 0;
    unsigned requests_ = 0;
    unsigned hits_ = 0;
    unsigned equal_ = 0;
    unsigned published_ = 0;
    bool disabled_ = false;
    std::thread::id owner_{};
    std::jthread coordinator_;
};
}
