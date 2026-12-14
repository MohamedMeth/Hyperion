#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace hyperion::gta {

enum class WorkerCapacityStatus {
    verified,
    group_unavailable,
    ambiguous_group,
    wide_affinity_mask,
    affinity_unavailable,
    cpu_sets_unavailable,
    no_eligible_processors,
};

struct WorkerCapacity {
    std::size_t physical_cores = 0;
    unsigned eligible_logical = 0;
    unsigned group = 0;
    unsigned system_groups = 0;
    bool heterogeneous = false;
    WorkerCapacityStatus status = WorkerCapacityStatus::group_unavailable;
};

constexpr const char* capacity_status(WorkerCapacityStatus status) noexcept {
    switch (status) {
    case WorkerCapacityStatus::verified: return "verified";
    case WorkerCapacityStatus::group_unavailable: return "group-unavailable";
    case WorkerCapacityStatus::ambiguous_group: return "cross-group-unverified";
    case WorkerCapacityStatus::wide_affinity_mask: return "wow64-mask-ambiguous";
    case WorkerCapacityStatus::affinity_unavailable: return "affinity-unavailable";
    case WorkerCapacityStatus::cpu_sets_unavailable: return "cpu-sets-unavailable";
    case WorkerCapacityStatus::no_eligible_processors: return "no-verified-processors";
    }
    return "unknown";
}

struct WorkerProcessor {
    ULONG id;
    WORD group;
    BYTE logical_index;
    BYTE core_index;
    BYTE efficiency_class;
    bool reserved_elsewhere;
};

constexpr WorkerCapacityStatus classify_worker_group(std::span<const USHORT> process_groups, WORD owner_group,
    DWORD active_group_processors, unsigned affinity_bits) noexcept {
    if (process_groups.empty()) return WorkerCapacityStatus::group_unavailable;
    if (process_groups.size() != 1 || process_groups.front() != owner_group)
        return WorkerCapacityStatus::ambiguous_group;
    if (active_group_processors > affinity_bits) return WorkerCapacityStatus::wide_affinity_mask;
    if (active_group_processors == 0) return WorkerCapacityStatus::affinity_unavailable;
    return WorkerCapacityStatus::verified;
}

inline WorkerCapacity evaluate_worker_capacity(WorkerCapacity result, std::span<const WorkerProcessor> processors,
    DWORD_PTR process_mask, std::span<const ULONG> selected_sets) noexcept {
    std::bitset<256> eligible_cores;
    std::bitset<std::numeric_limits<DWORD_PTR>::digits> eligible_processors;
    int efficiency = -1;
    for (const auto& cpu : processors) {
        if (cpu.group != result.group) {
            continue;
        }
        if (cpu.logical_index >= eligible_processors.size()) {
            result.status = WorkerCapacityStatus::wide_affinity_mask;
            result.heterogeneous = false;
            return result;
        }
        if (cpu.reserved_elsewhere || (process_mask & (DWORD_PTR{1} << cpu.logical_index)) == 0 ||
            (!selected_sets.empty() && std::find(selected_sets.begin(), selected_sets.end(), cpu.id) == selected_sets.end())) {
            continue;
        }
        eligible_processors.set(cpu.logical_index);
        eligible_cores.set(cpu.core_index);
        if (efficiency == -1) {
            efficiency = cpu.efficiency_class;
        } else if (efficiency != cpu.efficiency_class) {
            result.heterogeneous = true;
        }
    }
    result.physical_cores = eligible_cores.count();
    result.eligible_logical = static_cast<unsigned>(eligible_processors.count());
    result.status = result.eligible_logical ? WorkerCapacityStatus::verified : WorkerCapacityStatus::no_eligible_processors;
    return result;
}

namespace worker_capacity_detail {

template<class Procedure>
Procedure kernel32_function(const char* name) noexcept {
    const auto module = GetModuleHandleW(L"kernel32.dll");
    return module ? std::bit_cast<Procedure>(GetProcAddress(module, name)) : nullptr;
}

inline bool query_system_sets(std::vector<WorkerProcessor>& processors) {
    const auto query = kernel32_function<decltype(&GetSystemCpuSetInformation)>("GetSystemCpuSetInformation");
    if (!query) {
        return false;
    }
    std::vector<std::byte> bytes;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        ULONG used = 0;
        const auto capacity = static_cast<ULONG>(bytes.size());
        if (!query(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(bytes.data()), capacity,
                &used, GetCurrentProcess(), 0)) {
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || used <= capacity || used > 1024u * 1024u) {
                return false;
            }
            bytes.resize(used);
            continue;
        }
        if (used > capacity) {
            return false;
        }
        constexpr auto header_size = offsetof(SYSTEM_CPU_SET_INFORMATION, CpuSet);
        for (std::size_t offset = 0; offset < used;) {
            SYSTEM_CPU_SET_INFORMATION record{};
            const auto remaining = used - offset;
            if (remaining < header_size) {
                return false;
            }
            std::memcpy(&record, bytes.data() + offset, header_size);
            if (record.Size < header_size || record.Size > remaining) {
                return false;
            }
            if (record.Type == CpuSetInformation) {
                if (record.Size < sizeof(record)) {
                    return false;
                }
                std::memcpy(&record, bytes.data() + offset, sizeof(record));
                const auto& cpu = record.CpuSet;
                processors.push_back({cpu.Id, cpu.Group, cpu.LogicalProcessorIndex, cpu.CoreIndex,
                    cpu.EfficiencyClass, cpu.Allocated != 0 && cpu.AllocatedToTargetProcess == 0});
            }
            offset += record.Size;
        }
        return true;
    }
    return false;
}

inline bool query_process_sets(std::vector<ULONG>& selected_sets) {
    const auto query = kernel32_function<decltype(&GetProcessDefaultCpuSets)>("GetProcessDefaultCpuSets");
    if (!query) {
        return false;
    }
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        ULONG used = 0;
        const auto capacity = static_cast<ULONG>(selected_sets.size());
        if (query(GetCurrentProcess(), selected_sets.data(), capacity, &used)) {
            if (used > capacity) {
                return false;
            }
            selected_sets.resize(used);
            return true;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || used <= capacity || used > 4096) {
            return false;
        }
        selected_sets.resize(used);
    }
    return false;
}

}

inline WorkerCapacity query_worker_capacity() noexcept {
    WorkerCapacity result{};
    result.system_groups = GetActiveProcessorGroupCount();
    std::array<USHORT, 64> groups{};
    USHORT entries = static_cast<USHORT>(groups.size());
    GROUP_AFFINITY thread_group{};
    if (!GetProcessGroupAffinity(GetCurrentProcess(), &entries, groups.data()) || entries > groups.size() ||
        !GetThreadGroupAffinity(GetCurrentThread(), &thread_group)) {
        return result;
    }
    result.group = thread_group.Group;
    const auto group_processors = GetActiveProcessorCount(thread_group.Group);
    // WOW64 may fold processors 32–63 onto mask bits 0–31.
    result.status = classify_worker_group(std::span{groups}.first(entries), thread_group.Group, group_processors,
        std::numeric_limits<DWORD_PTR>::digits);
    if (result.status != WorkerCapacityStatus::verified) return result;
    DWORD_PTR process_mask = 0, system_mask = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) ||
        !process_mask || (process_mask & system_mask) != process_mask) {
        result.status = WorkerCapacityStatus::affinity_unavailable;
        return result;
    }
    result.status = WorkerCapacityStatus::cpu_sets_unavailable;
    try {
        std::vector<WorkerProcessor> processors;
        std::vector<ULONG> selected_sets;
        if (worker_capacity_detail::query_system_sets(processors) &&
            worker_capacity_detail::query_process_sets(selected_sets)) {
            return evaluate_worker_capacity(result, processors, process_mask, selected_sets);
        }
    } catch (...) {
        // Unverified topology deliberately preserves the single-worker fallback.
    }
    return result;
}

}
