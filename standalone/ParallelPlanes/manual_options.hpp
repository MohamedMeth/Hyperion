#pragma once
#include "optimization_registry.hpp"
#include <optional>
#include <string_view>

namespace hyperion::gta {

struct ManualOptions {
    unsigned bits;
    constexpr bool pacing() const { return bits & registry::pacing_bit; }
    constexpr bool collision() const { return bits & registry::collision_bit; }
    constexpr bool adaptive() const { return bits & registry::adaptive_bit; }
    constexpr bool texture_format() const { return bits & registry::texture_format_bit; }
    constexpr bool texture_copy() const { return bits & registry::texture_copy_bit; }
    constexpr bool model_stream() const { return bits & registry::model_stream_bit; }
    constexpr bool animation_pose() const { return bits & registry::animation_pose_bit; }
    constexpr bool visibility() const { return bits & registry::visibility_bit; }
    constexpr unsigned stencil() const { return (bits / registry::stencil_bit) & 3; }
};

constexpr std::optional<ManualOptions> parse_manual_options(std::wstring_view mode) {
    if (!mode.starts_with(L"manual") || mode.size() < 8 || mode.size() > 10 ||
        (mode.size() > 8 && mode[6] == L'0')) {
        return std::nullopt;
    }

    unsigned mask = 0;
    for (const wchar_t digit : mode.substr(6)) {
        if (digit < L'0' || digit > L'9') return std::nullopt;
        mask = mask * 10 + static_cast<unsigned>(digit - L'0');
    }
    const ManualOptions options{mask};
    if (options.bits >= registry::allowed_masks.size() || !registry::allowed_masks[options.bits]) {
        return std::nullopt;
    }
    return options;
}

}


