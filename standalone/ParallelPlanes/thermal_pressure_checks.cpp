#include "thermal_pressure.hpp"

#include <cstdio>

using namespace hyperion::gta;

static_assert(thermal_reason(0) == false && thermal_reason(2) == false);
static_assert(thermal_reason(1) == true && thermal_reason(3) == true);
static_assert(!thermal_reason(-1) && !thermal_reason(8));

constexpr bool state_transitions() {
    using enum ThermalState;
    ThermalPressureWindow window;
    return window.observe(normal) == unavailable &&
        window.observe(normal) == normal &&
        window.observe(throttled) == normal &&
        window.observe(normal) == normal &&
        window.observe(throttled) == normal &&
        window.observe(throttled) == throttled &&
        window.observe(unavailable) == throttled &&
        window.observe(unavailable) == unavailable &&
        window.observe(normal) == unavailable &&
        window.observe(normal) == normal;
}

static_assert(state_transitions());

int main() {
    ThermalZoneCounter disabled(false);
    if (disabled.read() != ThermalState::unavailable || !state_transitions()) return 1;
    ThermalZoneCounter host(true);
    const auto sample = host.read();
    std::printf("Host thermal reason: %s\n", sample == ThermalState::throttled ? "throttled" :
        sample == ThermalState::normal ? "normal" : "unavailable");
    return 0;
}
