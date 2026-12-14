#pragma once

#include <optional>
#include <windows.h>
#include <pdh.h>

namespace hyperion::gta {

enum class ThermalState { unavailable, normal, throttled };

constexpr std::optional<bool> thermal_reason(long reasons) noexcept {
    // Windows Thermal Zone Information: bit 0 is thermal; bit 1 is electrical.
    if (reasons < 0 || reasons > 3) return std::nullopt;
    return (reasons & 1) != 0;
}

class ThermalPressureWindow {
public:
    constexpr ThermalState observe(ThermalState sample) noexcept {
        if (sample != pending_) {
            pending_ = sample;
            consecutive_ = 0;
        }
        if (consecutive_ < 2 && ++consecutive_ == 2) stable_ = sample;
        return stable_;
    }
private:
    ThermalState stable_ = ThermalState::unavailable;
    ThermalState pending_ = ThermalState::unavailable;
    unsigned consecutive_ = 0;
};

class ThermalZoneCounter {
public:
    explicit ThermalZoneCounter(bool enabled) noexcept;
    ~ThermalZoneCounter();
    ThermalZoneCounter(const ThermalZoneCounter&) = delete;
    ThermalZoneCounter& operator=(const ThermalZoneCounter&) = delete;
    ThermalState read() const noexcept;
private:
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER reasons_ = nullptr;
};

}
