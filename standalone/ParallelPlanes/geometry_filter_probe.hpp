#pragma once

#include <array>
#include <cstdint>

namespace hyperion::gta {

using QuantizedPoint = std::array<std::int16_t, 3>;

struct QuantizedBounds {
    QuantizedPoint lower;
    QuantizedPoint upper;
};

// Exact acceptance of a closed segment in an integer coordinate frame.
// Invalid bounds stay eligible for the full owner-thread query.
constexpr bool may_hit_quantized_box(const QuantizedPoint& start, const QuantizedPoint& end,
    const QuantizedBounds& box) noexcept {
    for (std::size_t axis = 0; axis < start.size(); ++axis) {
        if (box.lower[axis] > box.upper[axis]) {
            return true;
        }
    }

    struct Fraction {
        std::int32_t numerator;
        std::int32_t denominator;
    };
    const auto less = [](Fraction left, Fraction right) {
        return static_cast<std::int64_t>(left.numerator) * right.denominator <
            static_cast<std::int64_t>(right.numerator) * left.denominator;
    };
    Fraction entry{0, 1};
    Fraction exit{1, 1};
    for (std::size_t axis = 0; axis < start.size(); ++axis) {
        const auto origin = static_cast<std::int32_t>(start[axis]);
        const auto delta = static_cast<std::int32_t>(end[axis]) - origin;
        if (delta == 0) {
            if (origin < box.lower[axis] || origin > box.upper[axis]) {
                return false;
            }
            continue;
        }
        const auto low = delta > 0
            ? Fraction{box.lower[axis] - origin, delta}
            : Fraction{origin - box.upper[axis], -delta};
        const auto high = delta > 0
            ? Fraction{box.upper[axis] - origin, delta}
            : Fraction{origin - box.lower[axis], -delta};
        if (less(entry, low)) {
            entry = low;
        }
        if (less(high, exit)) {
            exit = high;
        }
        if (less(exit, entry)) {
            return false;
        }
    }
    return true;
}

}

