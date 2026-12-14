#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <emmintrin.h>

namespace hyperion::gta {

using PackedRootFrame = std::array<std::int16_t, 8>;
using DecodedRootFrame = std::array<float, 8>;

inline DecodedRootFrame decode_root_frame(const PackedRootFrame& packed) noexcept {
    // These are the float constants loaded by GTA's Win32 x87 conversion loop.
    constexpr float rotation = std::bit_cast<float>(0x39800000u);
    constexpr float time = std::bit_cast<float>(0x3c888889u);
    constexpr float translation = std::bit_cast<float>(0x3a800000u);
    const auto data = _mm_loadu_si128(reinterpret_cast<const __m128i*>(packed.data()));
    const auto sign = _mm_cmpgt_epi16(_mm_setzero_si128(), data);
    const auto rotation_values = _mm_cvtepi32_ps(_mm_unpacklo_epi16(data, sign));
    const auto time_translation = _mm_cvtepi32_ps(_mm_unpackhi_epi16(data, sign));
    DecodedRootFrame decoded;
    _mm_storeu_ps(decoded.data(), _mm_mul_ps(rotation_values, _mm_set1_ps(rotation)));
    _mm_storeu_ps(decoded.data() + 4, _mm_mul_ps(time_translation,
        _mm_set_ps(translation, translation, translation, time)));
    return decoded;
}

}

