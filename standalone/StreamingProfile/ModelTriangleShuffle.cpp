#include "ModelTriangleShuffle.hpp"

#include <MinHook.h>
#include <cstring>
#include <windows.h>

namespace hyperion::gta {
namespace {

void* stock_entry;
std::uintptr_t stock_loop;
volatile LONG optimized_geometries;

constexpr std::array<std::uint8_t, 42> stock_read_prelude{
    0x8b, 0x46, 0x10, 0x85, 0xc0, 0x89, 0x44, 0x24, 0x10, 0x74, 0x4b,
    0x8b, 0x7e, 0x2c, 0x8b, 0xc8, 0x8d, 0x2c, 0xcd, 0x00, 0x00, 0x00,
    0x00, 0x55, 0x57, 0x53, 0xe8, 0xd4, 0xf6, 0x09, 0x00, 0x83, 0xc4,
    0x0c, 0x3b, 0xc5, 0x0f, 0x85, 0xa5, 0x00, 0x00, 0x00
};
constexpr std::array<std::uint8_t, 17> stock_continuation{
    0x8b, 0x46, 0x18, 0x33, 0xed, 0x3b, 0xc5, 0x89, 0x6c, 0x24, 0x10,
    0x0f, 0x8e, 0x47, 0x01, 0x00, 0x00
};

bool matches_code(std::uintptr_t address, const auto& bytes) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) != sizeof(region) ||
        region.State != MEM_COMMIT || region.Protect != PAGE_EXECUTE_READ) {
        return false;
    }
    const auto offset = address - reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    return offset <= region.RegionSize && bytes.size() <= region.RegionSize - offset &&
        std::memcmp(reinterpret_cast<const void*>(address), bytes.data(), bytes.size()) == 0;
}

// ECX receives the triangle count, EDI points at the stock geometry's triangle
// allocation. Each 8-byte record swaps its neighboring 16-bit fields.
// Leave the last one or two records to stock, preserving the stock register
// and EFLAGS outputs. The bridge makes no calls and restores XMM0.
__declspec(naked) void triangle_shuffle_bridge() {
    __asm {
        mov ecx, [esp + 10h]
        cmp ecx, 64
        jl use_stock
        cmp ecx, 100000h
        ja use_stock
        lock inc dword ptr [optimized_geometries]
        sub esp, 16
        movdqu [esp], xmm0
    shuffle_pair:
        movdqu xmm0, [edi]
        pshuflw xmm0, xmm0, 0b1h
        pshufhw xmm0, xmm0, 0b1h
        movdqu [edi], xmm0
        add edi, 16
        sub ecx, 2
        cmp ecx, 3
        jae shuffle_pair
        movdqu xmm0, [esp]
        add esp, 16
        jmp dword ptr [stock_loop]
    use_stock:
        jmp dword ptr [stock_entry]
    }
}

}

bool detail::add_triangle_shuffle_at(std::uintptr_t entry) noexcept {
    if (!IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE) ||
        !matches_code(entry, triangle_shuffle_stock)) {
        return false;
    }
    if (MH_CreateHook(reinterpret_cast<void*>(entry), reinterpret_cast<void*>(&triangle_shuffle_bridge),
            &stock_entry) != MH_OK) {
        return false;
    }
    stock_loop = entry + (triangle_shuffle_first_instruction - triangle_shuffle_entry);
    return true;
}

bool add_model_triangle_shuffle() noexcept {
    return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == 0x400000 &&
        matches_code(detail::triangle_shuffle_entry - stock_read_prelude.size(), stock_read_prelude) &&
        matches_code(detail::triangle_shuffle_entry + detail::triangle_shuffle_stock.size(), stock_continuation) &&
        detail::add_triangle_shuffle_at(detail::triangle_shuffle_entry);
}

long model_triangle_shuffle_uses() noexcept {
    return InterlockedCompareExchange(&optimized_geometries, 0, 0);
}

}
