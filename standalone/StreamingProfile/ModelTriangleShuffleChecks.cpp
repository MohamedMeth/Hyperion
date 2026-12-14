#include "ModelTriangleShuffle.hpp"

#include <MinHook.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include <windows.h>

namespace {

using namespace hyperion::gta;

struct Output {
    unsigned ecx, eax, edx, end, eflags;
    std::array<std::uint8_t, 16> xmm0;
    bool operator==(const Output&) const = default;
};

struct Fixture {
    using Operation = void(__cdecl*)(void*, unsigned, Output*);
    // Set up the stock kernel's registers and expected stack slot.
    static constexpr auto prelude = std::to_array<std::uint8_t>({
        0x57,                           // push edi
        0x8b, 0x7c, 0x24, 0x08,         // mov edi,[esp+8]
        0xff, 0x74, 0x24, 0x0c,         // push [esp+12] (count)
        0x83, 0xec, 0x10,               // sub esp,16
        0xb8, 0x55, 0x55, 0xab, 0x12,   // mov eax,0x12ab5555
        0xba, 0x66, 0x66, 0xcd, 0x34,   // mov edx,0x34cd6666
        0x66, 0x0f, 0x74, 0xc0,         // pcmpeqb xmm0,xmm0
    });
    // Capture the terminal contract before restoring normal calling convention.
    static constexpr auto epilogue = std::to_array<std::uint8_t>({
        0x9c,                           // pushfd
        0x56,                           // push esi
        0x8b, 0x74, 0x24, 0x2c,         // mov esi,[esp+44] (output)
        0x89, 0x0e,                     // mov [esi],ecx
        0x89, 0x46, 0x04,               // mov [esi+4],eax
        0x89, 0x56, 0x08,               // mov [esi+8],edx
        0x2b, 0x7c, 0x24, 0x24,         // sub edi,[esp+36] (original data)
        0x89, 0x7e, 0x0c,               // mov [esi+12],edi
        0x8b, 0x44, 0x24, 0x04,         // mov eax,[esp+4] (saved flags)
        0x89, 0x46, 0x10,               // mov [esi+16],eax
        0xf3, 0x0f, 0x7f, 0x46, 0x14,   // movdqu [esi+20],xmm0
        0x5e,                           // pop esi
        0x8d, 0x64, 0x24, 0x18,         // lea esp,[esp+24]
        0x5f,                           // pop edi
        0xc3,                           // ret
    });

    Fixture() {
        constexpr auto bytes = prelude.size() + detail::triangle_shuffle_stock.size() + epilogue.size();
        page = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!page) {
            return;
        }
        std::memcpy(page, prelude.data(), prelude.size());
        std::memcpy(page + prelude.size(), detail::triangle_shuffle_stock.data(),
            detail::triangle_shuffle_stock.size());
        std::memcpy(page + prelude.size() + detail::triangle_shuffle_stock.size(), epilogue.data(), epilogue.size());
        DWORD old = 0;
        if (VirtualProtect(page, bytes, PAGE_EXECUTE_READ, &old) &&
            FlushInstructionCache(GetCurrentProcess(), page, bytes)) {
            operation = reinterpret_cast<Operation>(page);
        }
    }

    ~Fixture() {
        if (page) {
            VirtualFree(page, 0, MEM_RELEASE);
        }
    }

    auto entry() const { return reinterpret_cast<std::uintptr_t>(page + prelude.size()); }

    std::uint8_t* page = nullptr;
    Operation operation = nullptr;
};

bool check_guarded_tail(const Fixture& candidate) {
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const auto size = system.dwPageSize;
    auto* const memory = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, static_cast<std::size_t>(size) * 2, MEM_RESERVE, PAGE_NOACCESS));
    if (!memory) {
        return false;
    }
    const bool ready = VirtualAlloc(memory, size, MEM_COMMIT, PAGE_READWRITE) == memory;
    if (ready) {
        Output output{};
        candidate.operation(memory + size - 64 * 8, 64, &output);
        candidate.operation(memory + size - 65 * 8, 65, &output);
    }
    return VirtualFree(memory, 0, MEM_RELEASE) && ready;
}

double benchmark(Fixture::Operation operation, unsigned records, unsigned repeat) {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(records) * 8, 0x73);
    Output output{};
    const auto start = std::chrono::steady_clock::now();
    for (unsigned iteration = 0; iteration < repeat; ++iteration) {
        operation(bytes.data(), records, &output);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    return std::chrono::duration<double, std::nano>(elapsed).count() / repeat;
}

}

int main() {
    Fixture original;
    Fixture candidate;
    if (!original.operation || !candidate.operation || MH_Initialize() != MH_OK ||
        detail::add_triangle_shuffle_at(original.entry() + 1) ||
        !detail::add_triangle_shuffle_at(candidate.entry()) || MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        return 2;
    }
    std::mt19937 random(8597362);
    unsigned checked = 0;
    unsigned optimized = 0;
    for (unsigned count = 0; count <= 513; ++count) {
        for (unsigned offset = 0; offset < 16; ++offset) {
            std::vector<std::uint8_t> expected(16 + count * 8);
            for (auto& byte : expected) {
                byte = static_cast<std::uint8_t>(random());
            }
            auto result = expected;
            Output stock_state{}, candidate_state{};
            original.operation(expected.data() + offset, count, &stock_state);
            candidate.operation(result.data() + offset, count, &candidate_state);
            if (result != expected || stock_state != candidate_state ||
                stock_state.end != count * 8 || candidate_state.ecx != 0) {
                std::fprintf(stderr, "Mismatch at %u records, offset %u.\n", count, offset);
                return 3;
            }
            ++checked;
            optimized += count >= 64;
        }
    }
    if (model_triangle_shuffle_uses() != static_cast<long>(optimized)) {
        return 4;
    }
    std::printf("Verified %u permutations and terminal states, %u optimized.\n", checked, optimized);
    if (!check_guarded_tail(candidate)) {
        return 5;
    }
    constexpr unsigned oversized = 0x10'0001;
    std::vector<std::uint8_t> oversized_triangles(oversized * 8);
    Output oversized_output{};
    const auto previous = model_triangle_shuffle_uses();
    candidate.operation(oversized_triangles.data(), oversized, &oversized_output);
    if (oversized_output.end != oversized * 8 || model_triangle_shuffle_uses() != previous) {
        return 6;
    }
    for (const unsigned records : {16u, 63u, 64u, 256u, 1024u, 4096u}) {
        constexpr unsigned repeat = 16'000'000 / 256;
        std::array<double, 5> stock{}, vectorized{};
        for (unsigned pass = 0; pass < stock.size(); ++pass) {
            if (pass % 2 == 0) {
                stock[pass] = benchmark(original.operation, records, repeat);
                vectorized[pass] = benchmark(candidate.operation, records, repeat);
            } else {
                vectorized[pass] = benchmark(candidate.operation, records, repeat);
                stock[pass] = benchmark(original.operation, records, repeat);
            }
        }
        std::sort(stock.begin(), stock.end());
        std::sort(vectorized.begin(), vectorized.end());
        std::printf("records=%u stock_ns=%.1f candidate_ns=%.1f\n", records, stock[2], vectorized[2]);
    }
    return MH_Uninitialize() == MH_OK ? 0 : 7;
}
