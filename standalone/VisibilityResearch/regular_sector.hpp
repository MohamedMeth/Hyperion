#pragma once
#include <cstdint>

namespace hyperion::gta {
inline constexpr unsigned regular_sector_width = 120;
inline constexpr unsigned regular_words = regular_sector_width * regular_sector_width * 2;
inline constexpr unsigned repeat_words = 16 * 16 * 3;

struct RegularSector {
    unsigned regular_word;
    unsigned repeat_word;

    constexpr explicit operator bool() const noexcept { return regular_word < regular_words; }
};

constexpr RegularSector regular_sector(int x, int y) noexcept {
    if (static_cast<unsigned>(x) >= regular_sector_width ||
        static_cast<unsigned>(y) >= regular_sector_width) {
        return {regular_words, repeat_words};
    }
    return {2u * (static_cast<unsigned>(y) * regular_sector_width + static_cast<unsigned>(x)),
        3u * (((static_cast<unsigned>(y) & 15u) << 4) + (static_cast<unsigned>(x) & 15u))};
}

constexpr bool regular_math_guard(std::uint16_t x87, std::uint32_t camera_x,
                                  std::uint32_t camera_y, std::uint32_t heading) noexcept {
    // Check the stock inputs by bit pattern so this guard does not alter x87 state.
    return (x87 & 0x3f) == 0x3f && (camera_x & 0x7fffffff) < 0x7f800000 &&
        (camera_y & 0x7fffffff) < 0x7f800000 && (heading & 0x7fffffff) <= 0x41000000;
}

inline bool regular_sector_is_empty(RegularSector sector,
        const volatile std::uintptr_t* regular, const volatile std::uintptr_t* repeat) noexcept {
    if (!sector) return false;
    // Preserve the stock primary, repeat +8, repeat +0, repeat +4, secondary ordering.
    return !regular[sector.regular_word] && !repeat[sector.repeat_word + 2] &&
        !repeat[sector.repeat_word] && !repeat[sector.repeat_word + 1] &&
        !regular[sector.regular_word + 1];
}
}
