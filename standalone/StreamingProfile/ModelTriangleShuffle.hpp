#pragma once

#include <array>
#include <cstdint>

namespace hyperion::gta {

bool add_model_triangle_shuffle() noexcept;
long model_triangle_shuffle_uses() noexcept;

namespace detail {

inline constexpr std::uintptr_t triangle_shuffle_entry = 0x74d307;
inline constexpr std::uintptr_t triangle_shuffle_first_instruction = 0x74d30f;
inline constexpr std::array<std::uint8_t, 44> triangle_shuffle_stock{
    0x8b, 0x4c, 0x24, 0x10, 0x85, 0xc9, 0x74, 0x24, 0x66, 0x8b, 0x07,
    0x66, 0x8b, 0x57, 0x02, 0x66, 0x89, 0x17, 0x66, 0x8b, 0x57, 0x06,
    0x66, 0x89, 0x47, 0x02, 0x66, 0x8b, 0x47, 0x04, 0x66, 0x89, 0x57,
    0x04, 0x66, 0x89, 0x47, 0x06, 0x83, 0xc7, 0x08, 0x49, 0x75, 0xdc
};

// The runtime caller additionally verifies the offline copy and executable fingerprint.
// Checks use an isolated executable fixture containing the same byte sequence.
bool add_triangle_shuffle_at(std::uintptr_t entry) noexcept;

}
}
