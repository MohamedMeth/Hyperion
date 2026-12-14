#include "animation_decode_probe.hpp"

#include <chrono>
#include <cstdio>
#include <utility>
#include <vector>

using namespace hyperion::gta;

__declspec(noinline) DecodedRootFrame decode_scalar(const PackedRootFrame& packed) {
    constexpr std::array<float, 8> factors{
        1.f / 4096, 1.f / 4096, 1.f / 4096, 1.f / 4096,
        std::bit_cast<float>(0x3c888889u), 1.f / 1024, 1.f / 1024, 1.f / 1024
    };
    DecodedRootFrame decoded;
    for (std::size_t n = 0; n < packed.size(); ++n) {
        // The extracted loop multiplies a signed integer by a 32-bit constant
        // in x87 precision before storing it to 32-bit float.
        decoded[n] = static_cast<float>(static_cast<double>(packed[n]) * factors[n]);
    }
    return decoded;
}

int main() {
    std::vector<PackedRootFrame> input;
    input.reserve(65536);
    for (int value = -32768; value <= 32767; ++value) {
        PackedRootFrame frame;
        for (unsigned component = 0; component < frame.size(); ++component) {
            const auto permuted = static_cast<std::uint16_t>(value + static_cast<int>(component) * 17911);
            frame[component] = std::bit_cast<std::int16_t>(permuted);
        }
        using Bits = std::array<std::uint32_t, 8>;
        if (std::bit_cast<Bits>(decode_scalar(frame)) != std::bit_cast<Bits>(decode_root_frame(frame))) {
            std::fprintf(stderr, "Root animation frame mismatch at input %d.\n", value);
            return 1;
        }
        input.push_back(frame);
    }

    std::vector<DecodedRootFrame> output(input.size());
    constexpr unsigned passes = 64;
    const auto elapsed = [&](auto decode) {
        const auto start = std::chrono::steady_clock::now();
        float checksum = 0;
        for (unsigned pass = 0; pass < passes; ++pass) {
            for (std::size_t index = 0; index < input.size(); ++index) {
                output[index] = decode(input[index]);
            }
            checksum += output[(1737 * pass) % output.size()][pass % 8];
        }
        const auto end = std::chrono::steady_clock::now();
        return std::pair{std::chrono::duration<double, std::milli>(end - start).count(), checksum};
    };
    for (int trial = 0; trial < 5; ++trial) {
        std::pair<double, float> scalar, simd;
        if (trial % 2) {
            scalar = elapsed(decode_scalar);
            simd = elapsed(decode_root_frame);
        } else {
            simd = elapsed(decode_root_frame);
            scalar = elapsed(decode_scalar);
        }
        if (scalar.second != simd.second) {
            return 1;
        }
        std::printf("Trial %d: scalar %.3f ms, SSE2 %.3f ms\n", trial + 1, scalar.first, simd.first);
    }
    std::printf("Verified each 16-bit value in every root frame component.\n");
}

