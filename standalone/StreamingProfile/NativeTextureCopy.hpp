#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>

namespace hyperion::gta {

struct StreamCopy {
    const void* source;
    std::uint32_t cursor_after;
};

inline constexpr unsigned min_native_copy = 8192;
inline constexpr unsigned max_native_copy = 524288;

constexpr bool range_contains(std::uintptr_t address, std::size_t bytes,
    std::uintptr_t start, std::size_t extent) noexcept {
    return address >= start && address - start <= extent && bytes <= extent - (address - start);
}

inline std::optional<StreamCopy> memory_stream_copy(
    std::uintptr_t start, std::uint32_t length, std::uint32_t cursor,
    std::uintptr_t out, std::uintptr_t stream, std::uint32_t bytes) noexcept {
    constexpr auto address_limit = (std::numeric_limits<std::uintptr_t>::max)();
    constexpr auto stream_header_size = 24u;
    if (!start || !out || !stream || bytes < min_native_copy || bytes > max_native_copy ||
        cursor > length || bytes > length - cursor || length > address_limit - start ||
        bytes > address_limit - out || stream_header_size > address_limit - stream) {
        return std::nullopt;
    }
    const auto data = start + cursor;
    if ((out < data + bytes && data < out + bytes) ||
        (out < stream + stream_header_size && stream < out + bytes) ||
        (start < stream + stream_header_size && stream < start + length)) {
        return std::nullopt;
    }
    return StreamCopy{reinterpret_cast<const void*>(data), cursor + bytes};
}

inline std::optional<StreamCopy> owned_texture_stream_copy(
    std::uintptr_t observed_start, std::uint32_t observed_bytes, std::uintptr_t stream_start,
    std::uint32_t stream_bytes, std::uint32_t cursor, std::uintptr_t out,
    std::uintptr_t stream, std::uint32_t bytes) noexcept {
    if (stream_start != observed_start || stream_bytes != observed_bytes) {
        return std::nullopt;
    }
    return memory_stream_copy(stream_start, stream_bytes, cursor, out, stream, bytes);
}

inline void apply_memory_stream_copy(void* stream, void* out, unsigned bytes, const StreamCopy& copy) noexcept {
    std::memcpy(out, copy.source, bytes);
    std::memcpy(static_cast<unsigned char*>(stream) + 12, &copy.cursor_after, sizeof(copy.cursor_after));
}

}

