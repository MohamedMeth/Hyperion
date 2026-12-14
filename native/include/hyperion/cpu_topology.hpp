#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace hyperion {

struct LogicalProcessor {
    std::uint16_t group;
    std::uint8_t logical_index;
    std::uint8_t core_index;
    std::uint8_t efficiency_class;
};

struct CpuTopology {
    std::vector<LogicalProcessor> logical_processors;
    std::size_t physical_cores = 0;
    bool heterogeneous = false;
};

// Windows 10 and later. Reports group-relative indices and Windows efficiency classes.
[[nodiscard]] CpuTopology query_cpu_topology();

}
