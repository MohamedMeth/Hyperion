#pragma once
#include <algorithm>
#include <cstdint>

namespace hyperion::gta {
constexpr std::uint32_t original_frame_ms = 14;

constexpr std::uint32_t ticks_until_frame(std::uint32_t ticks, std::uint32_t per_ms,
    std::uint32_t previous_ms) noexcept {
    if (!per_ms || per_ms > UINT32_MAX / original_frame_ms) {
        return 0;
    }
    const auto elapsed = (ticks / per_ms) - previous_ms;
    if (elapsed >= original_frame_ms) {
        return 0;
    }
    return (original_frame_ms - elapsed) * per_ms - ticks % per_ms;
}

class WaitGuard {
public:
    explicit constexpr WaitGuard(unsigned configured_100ns = 5000) noexcept
        : floor_(configured_100ns), slack_(configured_100ns) {}

    constexpr unsigned slack() const noexcept { return slack_; }

    // Three consecutive multi-millisecond overshoots suggest waiting no longer
    // helps this session. Fall back instead of extending the current frame.
    constexpr bool observe(unsigned late_100ns) noexcept {
        if (late_100ns >= 30000) {
            if (++consecutive_severe_ == 3) {
                return false;
            }
        } else {
            consecutive_severe_ = 0;
        }

        if (late_100ns >= 2500) {
            consecutive_clean_ = 0;
            const auto extra = std::min(late_100ns, 2500u);
            slack_ = std::min(30000u, slack_ + extra);
        } else if (++consecutive_clean_ == 128) {
            consecutive_clean_ = 0;
            slack_ -= std::min(slack_ - floor_, 500u);
        }
        return true;
    }

private:
    unsigned floor_;
    unsigned slack_;
    unsigned consecutive_severe_ = 0;
    unsigned consecutive_clean_ = 0;
};
}
