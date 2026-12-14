#include "thermal_pressure.hpp"

#include <cstddef>
#include <pdhmsg.h>

namespace hyperion::gta {

ThermalZoneCounter::ThermalZoneCounter(bool enabled) noexcept {
    if (enabled && PdhOpenQueryW(nullptr, 0, &query_) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(query_, L"\\Thermal Zone Information(*)\\Throttle Reasons",
                0, &reasons_) != ERROR_SUCCESS) {
            reasons_ = nullptr;
        }
    }
}

ThermalZoneCounter::~ThermalZoneCounter() {
    if (query_) PdhCloseQuery(query_);
}

ThermalState ThermalZoneCounter::read() const noexcept {
    if (!reasons_ || PdhCollectQueryData(query_) != ERROR_SUCCESS) return ThermalState::unavailable;

    // Bounded storage on the coordinator. Treat oversized or missing counter data as unavailable.
    alignas(PDH_FMT_COUNTERVALUE_ITEM_W) std::byte buffer[16384];
    auto* const values = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer);
    DWORD bytes = sizeof buffer, count = 0;
    if (PdhGetFormattedCounterArrayW(reasons_, PDH_FMT_LONG | PDH_FMT_NOCAP100, &bytes, &count,
            values) != ERROR_SUCCESS || count > sizeof buffer / sizeof *values) {
        return ThermalState::unavailable;
    }

    bool have_sample = false;
    for (DWORD index = 0; index < count; ++index) {
        const auto& reading = values[index].FmtValue;
        if (reading.CStatus != PDH_CSTATUS_VALID_DATA && reading.CStatus != PDH_CSTATUS_NEW_DATA) continue;
        if (const auto thermal = thermal_reason(reading.longValue)) {
            if (*thermal) return ThermalState::throttled;
            have_sample = true;
        }
    }
    return have_sample ? ThermalState::normal : ThermalState::unavailable;
}

}
