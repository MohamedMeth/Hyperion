#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace hyperion::gta::shadow {

struct Edge {
    std::uint16_t a;
    std::uint16_t b;
    friend bool operator==(Edge, Edge) = default;
};
static_assert(sizeof(Edge) == 4);

// The stock order is authoritative. The index is discarded at scope end or
// whenever the observed dense list is incompatible. All failures are read-only.
class Index {
public:
    static constexpr std::size_t table_size = 4096;
    static constexpr std::size_t maximum = table_size / 2;

    void invalidate() noexcept { indexed_ = false; }

    bool seed(std::span<Edge> dense, std::size_t size) noexcept {
        invalidate();
        if (size >= maximum || size > dense.size()) {
            return false;
        }
        if (++epoch_ == 0) {
            for (auto& slot : slots_) {
                slot.epoch = 0;
            }
            ++epoch_;
        }
        for (std::size_t i = 0; i < size; ++i) {
            const auto key = canonical(dense[i]);
            auto& slot = slots_[find(key)];
            if (slot.epoch == epoch_) {
                return false;
            }
            slot = {key, static_cast<std::uint16_t>(i), epoch_};
        }
        data_ = dense.data();
        size_ = size;
        indexed_ = true;
        return true;
    }

    bool try_toggle(std::span<Edge> dense, std::uint16_t& size, Edge edge) noexcept {
        if (!indexed_ || dense.data() != data_ || size_ != size || size >= maximum || size >= dense.size()) {
            return false;
        }
        const auto key = canonical(edge);
        const auto slot = find(key);
        if (slots_[slot].epoch != epoch_) {
            slots_[slot] = {key, size, epoch_};
            dense[size] = edge;
            size_ = ++size;
            return true;
        }

        const auto index = slots_[slot].dense;
        if (index >= size || canonical(dense[index]) != key) {
            return false;
        }
        const auto last = static_cast<std::uint16_t>(size - 1);
        const auto moved = dense[last];
        const auto moved_key = canonical(moved);
        if (index != last) {
            const auto old_moved_slot = find(moved_key);
            if (slots_[old_moved_slot].epoch != epoch_ || slots_[old_moved_slot].dense != last) {
                return false;
            }
        }

        erase(slot);
        if (index != last) {
            dense[index] = moved;
            slots_[find(moved_key)].dense = index;
        }
        size_ = size = last;
        return true;
    }

private:
    static constexpr std::size_t mask = table_size - 1;
    struct Slot {
        std::uint32_t key;
        std::uint16_t dense;
        std::uint32_t epoch;
    };

    static std::uint32_t canonical(Edge edge) noexcept {
        const auto low = edge.a < edge.b ? edge.a : edge.b;
        const auto high = edge.a < edge.b ? edge.b : edge.a;
        return static_cast<std::uint32_t>(low) << 16 | high;
    }

    static std::size_t home(std::uint32_t key) noexcept {
        key ^= key >> 16;
        key *= UINT32_C(0x7feb352d);
        key ^= key >> 15;
        return key & mask;
    }

    std::size_t find(std::uint32_t key) const noexcept {
        auto position = home(key);
        while (slots_[position].epoch == epoch_ && slots_[position].key != key) {
            position = (position + 1) & mask;
        }
        return position;
    }

    void erase(std::size_t hole) noexcept {
        for (auto cursor = (hole + 1) & mask; slots_[cursor].epoch == epoch_; cursor = (cursor + 1) & mask) {
            const auto start = home(slots_[cursor].key);
            if (((hole - start) & mask) < ((cursor - start) & mask)) {
                slots_[hole] = slots_[cursor];
                hole = cursor;
            }
        }
        slots_[hole].epoch = 0;
    }

    std::array<Slot, table_size> slots_{};
    std::uint32_t epoch_ = 0;
    Edge* data_ = nullptr;
    std::size_t size_ = 0;
    bool indexed_ = false;
};
}

