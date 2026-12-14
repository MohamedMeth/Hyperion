#pragma once
#include <cstdint>
#include <string_view>

namespace hyperion::gta {
inline constexpr unsigned lod_grid_width = 30;
inline constexpr unsigned lod_grid_cells = lod_grid_width * lod_grid_width;

constexpr unsigned lod_sector_index(int x, int y) noexcept {
    if (static_cast<unsigned>(x) >= lod_grid_width || static_cast<unsigned>(y) >= lod_grid_width) {
        return lod_grid_cells;
    }
    return static_cast<unsigned>(y) * lod_grid_width + static_cast<unsigned>(x);
}

constexpr bool can_skip_empty_lod(unsigned index, std::uintptr_t head, std::uint16_t x87) noexcept {
    return index < lod_grid_cells && !head && (x87 & 0x3f) == 0x3f;
}

constexpr bool visibility_launch_mode(std::wstring_view lower_mode, bool skip_lod,
                                     bool skip_regular = false) noexcept {
    if (lower_mode == (skip_lod ? L"visskip" : skip_regular ? L"visregular" : L"visobserve")) {
        return true;
    }
    // The dispatcher owns the optimization mask allowlist. This recheck only
    // accepts that launch mode's canonical spelling.
    if ((!skip_lod && !skip_regular) || !lower_mode.starts_with(L"manual") ||
        lower_mode.size() < 8 || lower_mode.size() > 10 ||
        (lower_mode.size() > 8 && lower_mode[6] == L'0')) {
        return false;
    }
    for (const wchar_t digit : lower_mode.substr(6)) {
        if (digit < L'0' || digit > L'9') return false;
    }
    return true;
}
}
