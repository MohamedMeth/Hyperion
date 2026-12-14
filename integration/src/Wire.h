#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cmath>
#include <type_traits>

namespace BridgeLab {
constexpr std::uint32_t Version = 0x48420101;
constexpr std::uint32_t MaxItems = 32768;
inline std::int64_t Now() {
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
inline std::int64_t Frequency() {
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    return f.QuadPart;
}
inline bool Eligible(float v) {
    return std::isfinite(v) && !std::signbit(v) && (v==0 || std::isnormal(v));
}

// No list nodes, callbacks, object pointers, handles or arbitrary commands in the payload.
// Both directions are single-writer. Signals hand off ownership of one fixed-size slot.
struct Request {
    std::uint32_t version, count;
    std::uint64_t ticket, generation;
    std::int64_t sent;
    float distance[MaxItems];
};
struct Result {
    std::uint32_t version, count;
    std::uint64_t ticket, generation;
    std::int64_t start, finish;
    std::uint32_t pid, tid, submitted, consumed, late, helperTid;
    std::int64_t helperBegin, helperEnd;
};
struct Mailbox {
    Request input;
    Result output;
    std::uint32_t order[MaxItems];
};
static_assert(std::is_trivially_copyable_v<Mailbox>);
static_assert(sizeof(Mailbox) < 270000);
}
