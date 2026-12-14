#include "worker_capacity.hpp"
#include "worker_policy.hpp"

#include <cstdio>

using namespace hyperion::gta;

constexpr USHORT single_group[] = {7};
constexpr USHORT spanning_groups[] = {7, 8};
static_assert(classify_worker_group({}, 0, 0, 32) == WorkerCapacityStatus::group_unavailable);
static_assert(classify_worker_group(single_group, 7, 16, 32) == WorkerCapacityStatus::verified);
static_assert(classify_worker_group(single_group, 8, 16, 32) == WorkerCapacityStatus::ambiguous_group);
static_assert(classify_worker_group(spanning_groups, 7, 16, 32) == WorkerCapacityStatus::ambiguous_group);
static_assert(classify_worker_group(single_group, 7, 64, 32) == WorkerCapacityStatus::wide_affinity_mask);
static_assert(classify_worker_group(single_group, 7, 64, 64) == WorkerCapacityStatus::verified);
static_assert(classify_worker_group(single_group, 7, 0, 32) == WorkerCapacityStatus::affinity_unavailable);

namespace {

bool expect(bool condition, const char* description) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", description);
    }
    return condition;
}

bool fixture_checks() {
    WorkerCapacity group{};
    group.group = 3;
    group.system_groups = 4;
    const WorkerProcessor fixture[] = {
        {10, 3, 0, 4, 0, false},
        {11, 3, 1, 4, 0, false},
        {12, 3, 2, 8, 1, true},
        {13, 3, 3, 9, 1, false},
        {14, 2, 0, 4, 0, false},
        {15, 3, 4, 2, 1, false},
    };
    const auto capacity = evaluate_worker_capacity(group, fixture, 0xFu, {});
    const ULONG smt[] = {10, 11, 12, 14, 15};
    const auto restricted = evaluate_worker_capacity(group, fixture, 0xFu, smt);
    const ULONG unavailable[] = {12, 14, 15};
    const auto empty = evaluate_worker_capacity(group, fixture, 0xFu, unavailable);
    constexpr auto mask_width = static_cast<BYTE>(std::numeric_limits<DWORD_PTR>::digits);
    const WorkerProcessor folded[] = {{10, 3, 0, 4, 0, false}, {17, 3, mask_width, 8, 1, false}};
    const auto unverified = evaluate_worker_capacity(group, folded, 1, {});
    return expect(capacity.status == WorkerCapacityStatus::verified && capacity.eligible_logical == 3 &&
            capacity.physical_cores == 2 && capacity.heterogeneous, "group, affinity, reservation and SMT filtering") &&
        expect(restricted.eligible_logical == 2 && restricted.physical_cores == 1 && !restricted.heterogeneous &&
            collision_workers(2, restricted.physical_cores, restricted.eligible_logical) == 1,
            "process defaults and one-core SMT capacity") &&
        expect(empty.status == WorkerCapacityStatus::no_eligible_processors && empty.eligible_logical == 0,
            "no intersection falls back") &&
        expect(unverified.status == WorkerCapacityStatus::wide_affinity_mask && unverified.eligible_logical == 0 &&
            collision_workers(2, unverified.physical_cores, unverified.eligible_logical) == 1,
            "wide or unknown affinity cannot enable two workers");
}

bool host_checks() {
    const auto host = query_worker_capacity();
    std::printf("Win32 host: capacity=%s group=%u groups=%u physical=%zu logical=%u auto_workers=%u\n",
        capacity_status(host.status), host.group, host.system_groups, host.physical_cores, host.eligible_logical,
        collision_workers(0, host.physical_cores, host.eligible_logical));
    if (host.status != WorkerCapacityStatus::verified) {
        return expect(host.eligible_logical == 0 && collision_workers(2, host.physical_cores, host.eligible_logical) == 1,
            "host reports unknown affinity conservatively");
    }

    DWORD_PTR original_mask = 0, system_mask = 0;
    std::vector<WorkerProcessor> processors;
    std::vector<ULONG> original_sets;
    if (!expect(GetProcessAffinityMask(GetCurrentProcess(), &original_mask, &system_mask) &&
            worker_capacity_detail::query_system_sets(processors) &&
            worker_capacity_detail::query_process_sets(original_sets), "read live process fixtures")) {
        return false;
    }
    const auto candidate = std::find_if(processors.begin(), processors.end(), [&](const auto& cpu) {
        return cpu.group == host.group && !cpu.reserved_elsewhere &&
            cpu.logical_index < std::numeric_limits<DWORD_PTR>::digits &&
            (original_mask & (DWORD_PTR{1} << cpu.logical_index)) != 0 &&
            (original_sets.empty() || std::find(original_sets.begin(), original_sets.end(), cpu.id) != original_sets.end());
    });
    if (!expect(candidate != processors.end(), "identify eligible fixture processor")) {
        return false;
    }
    const auto id = candidate->id;
    const auto set_process_sets = worker_capacity_detail::kernel32_function<decltype(&SetProcessDefaultCpuSets)>(
        "SetProcessDefaultCpuSets");
    if (!expect(set_process_sets && set_process_sets(GetCurrentProcess(), &id, 1) != FALSE,
            "set fixture process CPU set")) {
        return false;
    }
    const auto selected = query_worker_capacity();
    const bool reset_sets = set_process_sets(GetCurrentProcess(), original_sets.data(),
        static_cast<ULONG>(original_sets.size())) != FALSE;
    if (!expect(reset_sets && selected.status == WorkerCapacityStatus::verified &&
            selected.physical_cores == 1 && selected.eligible_logical == 1, "honor and restore fixture process default set")) {
        return false;
    }
    if (!expect(SetProcessAffinityMask(GetCurrentProcess(), DWORD_PTR{1} << candidate->logical_index) != FALSE,
            "set fixture process hard affinity")) {
        return false;
    }
    const auto affined = query_worker_capacity();
    const bool reset_mask = SetProcessAffinityMask(GetCurrentProcess(), original_mask) != FALSE;
    return expect(reset_mask && affined.status == WorkerCapacityStatus::verified && affined.physical_cores == 1 &&
        affined.eligible_logical == 1, "honor and restore fixture process hard affinity");
}

}

int main() {
    if (!fixture_checks() || !host_checks()) {
        return 1;
    }
    std::puts("Worker capacity policy and native host checks passed.");
    return 0;
}
