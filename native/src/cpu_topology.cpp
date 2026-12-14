#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include <hyperion/cpu_topology.hpp>

#include <algorithm>
#include <cstring>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace hyperion {

CpuTopology query_cpu_topology() {
    CpuTopology topology;
    ULONG length = 0;
    std::vector<std::byte> buffer;
    for (;;) {
        const auto capacity = static_cast<ULONG>(buffer.size());
        if (GetSystemCpuSetInformation(
                reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()),
                capacity, &length, nullptr, 0)) {
            break;
        }
        const auto error = GetLastError();
        if (error != ERROR_INSUFFICIENT_BUFFER || length <= capacity) {
            throw std::system_error(static_cast<int>(error), std::system_category(),
                "GetSystemCpuSetInformation");
        }
        buffer.resize(length);
    }

    if (length > buffer.size()) {
        throw std::runtime_error("invalid Windows CPU set buffer length");
    }
    constexpr auto header_size = offsetof(SYSTEM_CPU_SET_INFORMATION, CpuSet);
    std::set<std::pair<std::uint16_t, std::uint8_t>> cores;
    for (std::size_t offset = 0; offset < length;) {
        SYSTEM_CPU_SET_INFORMATION record{};
        const auto remaining = length - offset;
        if (remaining < header_size) {
            throw std::runtime_error("truncated Windows CPU set header");
        }
        std::memcpy(&record, buffer.data() + offset, header_size);
        if (record.Size < header_size || record.Size > remaining) {
            throw std::runtime_error("invalid Windows CPU set record size");
        }
        if (record.Type == CpuSetInformation) {
            if (record.Size < sizeof(record)) {
                throw std::runtime_error("truncated Windows CPU set record");
            }
            std::memcpy(&record, buffer.data() + offset, sizeof(record));
            const auto& cpu = record.CpuSet;
            cores.emplace(cpu.Group, cpu.CoreIndex);
            topology.logical_processors.push_back({
                cpu.Group, cpu.LogicalProcessorIndex, cpu.CoreIndex, cpu.EfficiencyClass
            });
        }
        offset += record.Size;
    }
    topology.physical_cores = cores.size();
    if (!topology.logical_processors.empty()) {
        const auto first_class = topology.logical_processors.front().efficiency_class;
        topology.heterogeneous = std::any_of(topology.logical_processors.begin(),
            topology.logical_processors.end(), [first_class](const LogicalProcessor& cpu) {
                return cpu.efficiency_class != first_class;
            });
    }
    return topology;
}

}
