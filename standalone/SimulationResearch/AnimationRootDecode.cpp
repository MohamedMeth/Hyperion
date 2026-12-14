#include "AnimationRootDecode.hpp"

#include <MinHook.h>
#include <bit>
#include <cstring>
#include <emmintrin.h>
#include <windows.h>

namespace hyperion::gta {
namespace {

constexpr float time_factor = std::bit_cast<float>(0x3c888889u);
constexpr float quaternion_factor = 1.f / 4096;
constexpr float translation_factor = 1.f / 1024;
void* stock_root_setup;
void* stock_rotation_setup;
std::uintptr_t stock_root_loop;
std::uintptr_t stock_rotation_loop;
volatile LONG decoded_root_sequences;
volatile LONG decoded_rotation_sequences;

bool stock_region(std::uintptr_t address, std::size_t bytes, DWORD protection) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) != sizeof(region) ||
        region.State != MEM_COMMIT || region.Protect != protection) {
        return false;
    }
    const auto offset = address - reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    return offset <= region.RegionSize && bytes <= region.RegionSize - offset;
}

bool stock_routine() noexcept {
    constexpr std::size_t size = 0x200;
    constexpr std::uintptr_t address = 0x4d0d40;
    if (!stock_region(address, size, PAGE_EXECUTE_READ)) {
        return false;
    }
    const auto* const bytes = reinterpret_cast<const std::uint8_t*>(address);
    std::uint64_t checksum = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < size; ++i) {
        checksum = (checksum ^ bytes[i]) * 0x100000001b3ull;
    }
    if (checksum != 0x156f84843c6b05d2ull) {
        return false;
    }
    constexpr std::uintptr_t factor_address[]{0x858bfc, 0x859044, 0x85c6d4};
    constexpr float factor_value[]{quaternion_factor, time_factor, translation_factor};
    for (unsigned i = 0; i < 3; ++i) {
        if (!stock_region(factor_address[i], sizeof(float), PAGE_READONLY) ||
            std::memcmp(reinterpret_cast<const void*>(factor_address[i]), &factor_value[i], sizeof(float)) != 0) {
            return false;
        }
    }
    return true;
}

void __cdecl decode_root_prefix(const std::int16_t* src, float* dst, unsigned frames) noexcept {
    for (; frames; --frames, src += 8, dst += 8) {
        const auto in = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        const auto sign = _mm_cmpgt_epi16(_mm_setzero_si128(), in);
        const auto q = _mm_cvtepi32_ps(_mm_unpacklo_epi16(in, sign));
        const auto t = _mm_cvtepi32_ps(_mm_unpackhi_epi16(in, sign));
        _mm_storeu_ps(dst, _mm_mul_ps(q, _mm_set1_ps(quaternion_factor)));
        _mm_storeu_ps(dst + 4, _mm_mul_ps(t, _mm_set_ps(translation_factor, translation_factor, translation_factor, 0.f)));
        const int time = src[4];
        __asm {
            mov eax, dst
            fild time
            fmul time_factor
            fstp dword ptr [eax + 10h]
        }
    }
}

void __cdecl decode_rotation_prefix(const std::int16_t* src, float* dst, unsigned frames) noexcept {
    const auto factor = _mm_set1_ps(quaternion_factor);
    for (; frames; --frames, src += 5, dst += 5) {
        const auto in = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src));
        const auto sign = _mm_cmpgt_epi16(_mm_setzero_si128(), in);
        const auto q = _mm_cvtepi32_ps(_mm_unpacklo_epi16(in, sign));
        _mm_storeu_ps(dst, _mm_mul_ps(q, factor));
        const int time = src[4];
        __asm {
            mov eax, dst
            fild time
            fmul time_factor
            fstp dword ptr [eax + 10h]
        }
    }
}

// Entry register contract from the verified post-allocation, positive-count
// path: EAX is source, EDI is destination, ESI is the sequence, EDX is zero.
// The final scalar frame runs from the original loop header.
__declspec(naked) void decode_bridge() {
    __asm {
        movsx ecx, word ptr [esi + 6]
        cmp ecx, 16
        jl use_stock
        test eax, eax
        jz use_stock
        test edi, edi
        jz use_stock
        test byte ptr [esi + 4], 4
        jz use_stock
        test byte ptr [esi + 4], 2
        jnz root_bounds
        cmp ecx, 32
        jl use_stock
        push eax
        imul ecx, ecx, 10
        add ecx, eax
        jc discard_guard
        cmp ecx, edi
        jbe disjoint
        movsx ecx, word ptr [esi + 6]
        imul ecx, ecx, 20
        jmp check_output
    root_bounds:
        push eax
        shl ecx, 4
        add ecx, eax
        jc discard_guard
        cmp ecx, edi
        jbe disjoint
        movsx ecx, word ptr [esi + 6]
        shl ecx, 5
    check_output:
        add ecx, edi
        jc discard_guard
        cmp ecx, eax
        ja discard_guard
    disjoint:
        push ebp
        mov ebp, esp
        sub esp, 527
        and esp, 0fffffff0h
        fxsave [esp]
        cmp byte ptr [esp + 4], 0
        jne restore_stock
        test word ptr [esp + 2], 80h
        jnz restore_stock
        mov cx, word ptr [esp]
        and cx, 3fh
        cmp cx, 3fh
        jne restore_stock
        movsx ecx, word ptr [esi + 6]
        dec ecx
        push ecx
        push edi
        push eax
        test byte ptr [esi + 4], 2
        jz decode_rotation
        call decode_root_prefix
        jmp restore_xmm
    decode_rotation:
        call decode_rotation_prefix
    restore_xmm:
        add esp, 12
        movdqa xmm0, [esp + 160]
        movdqa xmm1, [esp + 176]
        movdqa xmm2, [esp + 192]
        movdqa xmm3, [esp + 208]
        movdqa xmm4, [esp + 224]
        movdqa xmm5, [esp + 240]
        movdqa xmm6, [esp + 256]
        movdqa xmm7, [esp + 272]
        mov esp, ebp
        pop ebp
        pop eax
        movsx edx, word ptr [esi + 6]
        dec edx
        mov ecx, edx
        test byte ptr [esi + 4], 2
        jz finish_rotation
        shl ecx, 4
        lea eax, [eax + ecx + 14]
        lea ecx, [edi + ecx * 2 + 28]
        lock inc dword ptr [decoded_root_sequences]
        jmp dword ptr [stock_root_loop]
    finish_rotation:
        imul ecx, ecx, 10
        lea eax, [eax + ecx + 4]
        lea ecx, [edi + ecx * 2 + 8]
        lock inc dword ptr [decoded_rotation_sequences]
        jmp dword ptr [stock_rotation_loop]
    restore_stock:
        mov esp, ebp
        pop ebp
    discard_guard:
        pop eax
    use_stock:
        test byte ptr [esi + 4], 2
        jz use_stock_rotation
        jmp dword ptr [stock_root_setup]
    use_stock_rotation:
        jmp dword ptr [stock_rotation_setup]
    }
}

}

bool detail::add_animation_root_decode_at(std::uintptr_t entry) noexcept {
    constexpr std::uint8_t expected_root_setup[]{0x8d, 0x4f, 0x1c, 0x83, 0xc0, 0x0e};
    constexpr std::uint8_t expected_rotation_setup[]{0x8d, 0x4f, 0x08, 0x83, 0xc0, 0x04, 0xeb, 0x06};
    const auto rotation_entry = entry + (rotation_decode_setup - root_decode_setup);
    if (!IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE) ||
        !stock_region(entry, rotation_entry - entry + sizeof(expected_rotation_setup), PAGE_EXECUTE_READ) ||
        std::memcmp(reinterpret_cast<const void*>(entry), expected_root_setup, sizeof(expected_root_setup)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(rotation_entry), expected_rotation_setup,
            sizeof(expected_rotation_setup)) != 0 ||
        MH_CreateHook(reinterpret_cast<void*>(entry), reinterpret_cast<void*>(&decode_bridge),
            &stock_root_setup) != MH_OK ||
        MH_CreateHook(reinterpret_cast<void*>(rotation_entry), reinterpret_cast<void*>(&decode_bridge),
            &stock_rotation_setup) != MH_OK) {
        return false;
    }
    stock_root_loop = entry + (root_decode_loop - root_decode_setup);
    stock_rotation_loop = rotation_entry + (rotation_decode_loop - rotation_decode_setup);
    return true;
}

bool add_animation_root_decode() noexcept {
    return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == 0x400000 &&
        stock_routine() &&
        detail::add_animation_root_decode_at(detail::root_decode_setup);
}

long animation_root_decode_uses() noexcept {
    return InterlockedCompareExchange(&decoded_root_sequences, 0, 0);
}

long animation_rotation_decode_uses() noexcept {
    return InterlockedCompareExchange(&decoded_rotation_sequences, 0, 0);
}

}
