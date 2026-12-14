#pragma once

#include <cstdint>

namespace hyperion::gta {

bool add_animation_root_decode() noexcept;
long animation_root_decode_uses() noexcept;
long animation_rotation_decode_uses() noexcept;

namespace detail {

inline constexpr std::uintptr_t root_decode_setup = 0x4d0d8f;
inline constexpr std::uintptr_t root_decode_loop = 0x4d0d95;
inline constexpr std::uintptr_t rotation_decode_setup = 0x4d0e82;
inline constexpr std::uintptr_t rotation_decode_loop = 0x4d0e90;
bool add_animation_root_decode_at(std::uintptr_t entry) noexcept;

}
}
