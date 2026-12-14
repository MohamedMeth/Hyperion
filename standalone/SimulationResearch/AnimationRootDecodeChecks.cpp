#include "AnimationRootDecode.hpp"

#include <MinHook.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <vector>
#include <windows.h>

namespace {
using namespace hyperion::gta;
constexpr auto routine_start = 0x4d0d40u;
constexpr auto routine_end = 0x4d0f40u;
constexpr auto text_offset = 0x400u;
constexpr auto text_address = 0x401000u;
constexpr auto rdata_offset = 0x456800u;
constexpr auto rdata_address = 0x858000u;
constexpr std::array factor_addresses{0x858bfcu, 0x859044u, 0x85c6d4u};
constexpr std::array factor_bits{0x39800000u, 0x3c888889u, 0x3a800000u};

using RootFrame = std::array<std::int16_t, 8>;
using OutputFrame = std::array<std::uint32_t, 8>;
using RotationFrame = std::array<std::int16_t, 5>;
using RotationOutput = std::array<std::uint32_t, 5>;

struct Sequence {
    unsigned name = 0;
    unsigned short flags = 14; // Translation, compressed, and caller-owned input memory.
    unsigned short frames;
    const void* input;
};

static_assert(sizeof(Sequence) == 12);

bool read_at(std::ifstream& file, unsigned offset, auto& data) {
    return file.seekg(offset).read(reinterpret_cast<char*>(&data), sizeof(data)).good();
}

struct Fixture {
    using Decode = void(__thiscall*)(Sequence*, void*);

    explicit Fixture(const char* path) {
        std::ifstream file(path, std::ios::binary);
        std::array<unsigned char, routine_end - routine_start> instructions{};
        if (!read_at(file, text_offset + routine_start - text_address, instructions)) {
            return;
        }
        for (std::size_t i = 0; i < factors.size(); ++i) {
            if (!read_at(file, rdata_offset + factor_addresses[i] - rdata_address, factors[i]) ||
                factors[i] != factor_bits[i]) {
                return;
            }
        }
        unsigned constants = 0;
        for (std::size_t i = 0; i + 6 <= instructions.size(); ++i) {
            if (instructions[i] != 0xd8 || instructions[i + 1] != 0x0d) {
                continue;
            }
            unsigned operand;
            std::memcpy(&operand, instructions.data() + i + 2, sizeof(operand));
            const auto found = std::find(factor_addresses.begin(), factor_addresses.end(), operand);
            if (found == factor_addresses.end()) {
                return;
            }
            operand = reinterpret_cast<unsigned>(&factors[found - factor_addresses.begin()]);
            std::memcpy(instructions.data() + i + 2, &operand, sizeof(operand));
            ++constants;
        }
        if (constants != 13) {
            return;
        }
        // This fixture supplies separate caller-owned buffers, so game allocation
        // and free calls are unreachable. Trap if that invariant is violated.
        for (const auto address : {0x4d0d76u, 0x4d0e69u, 0x4d0f16u}) {
            auto* const call = instructions.data() + address - routine_start;
            if (*call != 0xe8) {
                return;
            }
            *call = 0xcc;
        }
        code = VirtualAlloc(nullptr, instructions.size(), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!code) {
            return;
        }
        std::memcpy(code, instructions.data(), instructions.size());
        DWORD old = 0;
        if (VirtualProtect(code, instructions.size(), PAGE_EXECUTE_READ, &old) &&
            FlushInstructionCache(GetCurrentProcess(), code, instructions.size())) {
            decode = reinterpret_cast<Decode>(code);
        }
    }

    ~Fixture() {
        if (code) {
            VirtualFree(code, 0, MEM_RELEASE);
        }
    }

    auto entry() const { return reinterpret_cast<std::uintptr_t>(code) + detail::root_decode_setup - routine_start; }

    std::array<unsigned, 3> factors{};
    void* code = nullptr;
    Decode decode = nullptr;
};

unsigned short run(Fixture::Decode decode, Sequence& sequence, void* output, bool stack_live = false) {
    __asm fnclex
    if (stack_live) {
        __asm fld1
    }
    decode(&sequence, output);
    unsigned short status;
    __asm fnstsw status
    if (stack_live) {
        __asm fstp st(0)
    }
    return status;
}

double benchmark(Fixture::Decode decode, const void* data, unsigned short frames, unsigned short flags) {
    std::vector<OutputFrame> output(frames);
    constexpr unsigned iterations = 70'000;
    const auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < iterations; ++i) {
        Sequence sequence{0, flags, frames, data};
        decode(&sequence, output.data());
    }
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / iterations;
}

void compare_timings(const Fixture& stock, const Fixture& candidate, const void* data,
    unsigned short flags) {
    for (const unsigned short count : std::array<unsigned short, 8>{4, 8, 16, 31, 32, 64, 128, 256}) {
        std::array<double, 5> original{}, modified{};
        for (unsigned pass = 0; pass < original.size(); ++pass) {
            if (pass % 2) {
                modified[pass] = benchmark(candidate.decode, data, count, flags);
                original[pass] = benchmark(stock.decode, data, count, flags);
            } else {
                original[pass] = benchmark(stock.decode, data, count, flags);
                modified[pass] = benchmark(candidate.decode, data, count, flags);
            }
        }
        std::sort(original.begin(), original.end());
        std::sort(modified.begin(), modified.end());
        std::printf("track=%s frames=%u stock_ns=%.1f candidate_ns=%.1f\n",
            ((flags & 2) ? "root" : "rotation"), static_cast<unsigned>(count), original[2], modified[2]);
    }
}

bool check_rotation_fallback(const Fixture& stock, const Fixture& candidate, const RotationFrame* input,
    const bool overlapping) {
    constexpr unsigned short frames = 33;
    std::array<RotationOutput, frames> live_stock{}, live_candidate{};
    Sequence a{0, 12, frames, input}, b = a;
    if (overlapping) {
        std::memcpy(live_stock.data(), input, frames * sizeof(RotationFrame));
        live_candidate = live_stock;
        a.input = live_stock.data();
        b.input = live_candidate.data();
    }
    const auto before = animation_rotation_decode_uses();
    const auto a_status = run(stock.decode, a, live_stock.data(), !overlapping);
    const auto b_status = run(candidate.decode, b, live_candidate.data(), !overlapping);
    return live_stock == live_candidate && a_status == b_status &&
        animation_rotation_decode_uses() == before;
}

template<class PackedFrame, class DecodedFrame>
bool check_threshold(const Fixture& stock, const Fixture& candidate, const PackedFrame* input,
    unsigned short flags, unsigned short threshold, long (*uses)() noexcept) {
    for (const auto frames : {static_cast<unsigned short>(threshold - 1), threshold,
             static_cast<unsigned short>(threshold + 1)}) {
        std::vector<DecodedFrame> output_stock(frames), output_candidate(frames);
        Sequence a{0, flags, frames, input}, b = a;
        const auto before = uses();
        const auto a_status = run(stock.decode, a, output_stock.data());
        const auto b_status = run(candidate.decode, b, output_candidate.data());
        if (output_stock != output_candidate || a_status != b_status ||
            uses() != before + (frames >= threshold)) {
            return false;
        }
    }
    return true;
}

}

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    const Fixture stock(argv[1]), candidate(argv[1]);
    if (!stock.decode || !candidate.decode || MH_Initialize() != MH_OK ||
        !detail::add_animation_root_decode_at(candidate.entry()) || MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        std::fprintf(stderr, "Could not prepare exact decode fixture.\n");
        return 3;
    }
    std::mt19937 random(734693);
    std::vector<RootFrame> input(65536);
    std::vector<RotationFrame> rotation_input(input.size());
    for (unsigned i = 0; i < input.size(); ++i) {
        auto& key = input[i];
        for (auto& field : key) {
            field = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(random()));
        }
        key[4] = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(i));
        std::copy_n(key.begin(), rotation_input[i].size(), rotation_input[i].begin());
    }
    unsigned short original_control;
    __asm fnstcw original_control
    unsigned cases = 0;
    for (unsigned round = 0; round < 4; ++round) {
        const auto control = static_cast<unsigned short>((original_control & ~0xc00u) | (round << 10));
        __asm fldcw control
        std::vector<OutputFrame> expected(257), result(257);
        std::vector<RotationOutput> rotation_expected(257), rotation_result(257);
        for (unsigned offset = 0; offset < input.size(); offset += 257) {
            auto count = static_cast<unsigned short>(std::min<std::size_t>(input.size() - offset, 257));
            Sequence a{0, 14, count, input.data() + offset}, b = a;
            const auto stock_state = run(stock.decode, a, expected.data());
            const auto candidate_state = run(candidate.decode, b, result.data());
            if (expected != result || stock_state != candidate_state || a.flags != b.flags ||
                reinterpret_cast<const void*>(a.input) != expected.data() ||
                reinterpret_cast<const void*>(b.input) != result.data()) {
                std::fprintf(stderr, "Mismatch at rounding=%u offset=%u stock_status=%04x candidate_status=%04x.\n",
                    round, offset, stock_state, candidate_state);
                return 4;
            }
            a = {0, 12, count, rotation_input.data() + offset};
            b = a;
            const auto rotation_stock_state = run(stock.decode, a, rotation_expected.data());
            const auto rotation_candidate_state = run(candidate.decode, b, rotation_result.data());
            if (rotation_expected != rotation_result || rotation_stock_state != rotation_candidate_state ||
                a.flags != b.flags || a.input != rotation_expected.data() || b.input != rotation_result.data()) {
                std::fprintf(stderr, "Rotation mismatch at rounding=%u offset=%u.\n", round, offset);
                return 4;
            }
            ++cases;
        }
    }
    __asm fldcw original_control
    if (animation_root_decode_uses() != static_cast<long>(cases - 4) ||
        animation_rotation_decode_uses() != static_cast<long>(cases - 4)) {
        return 5;
    }
    constexpr unsigned short frames = 33;
    std::array<OutputFrame, frames> live_stock{}, live_candidate{};
    Sequence a{0, 14, frames, input.data()}, b = a;
    const auto a_status = run(stock.decode, a, live_stock.data(), true);
    const auto b_status = run(candidate.decode, b, live_candidate.data(), true);
    if (live_stock != live_candidate || a_status != b_status ||
        animation_root_decode_uses() != static_cast<long>(cases - 4)) {
        return 6;
    }
    std::memcpy(live_stock.data(), input.data(), frames * sizeof(RootFrame));
    live_candidate = live_stock;
    a = {0, 14, frames, reinterpret_cast<const RootFrame*>(live_stock.data())};
    b = {0, 14, frames, reinterpret_cast<const RootFrame*>(live_candidate.data())};
    const auto overlap_stock_state = run(stock.decode, a, live_stock.data());
    const auto overlap_candidate_state = run(candidate.decode, b, live_candidate.data());
    if (live_stock != live_candidate || overlap_stock_state != overlap_candidate_state ||
        animation_root_decode_uses() != static_cast<long>(cases - 4)) {
        return 7;
    }
    if (!check_rotation_fallback(stock, candidate, rotation_input.data(), false) ||
        !check_rotation_fallback(stock, candidate, rotation_input.data(), true) ||
        !check_threshold<RootFrame, OutputFrame>(stock, candidate, input.data(), 14, 16,
            &animation_root_decode_uses) ||
        !check_threshold<RotationFrame, RotationOutput>(stock, candidate, rotation_input.data(), 12,
            32, &animation_rotation_decode_uses)) {
        return 8;
    }
    std::printf("Verified %u sequences per layout across four x87 rounding modes "
        "with all 65,536 times.\n", cases);
    compare_timings(stock, candidate, input.data(), 14);
    compare_timings(stock, candidate, rotation_input.data(), 12);
    return MH_Uninitialize() == MH_OK ? 0 : 9;
}
