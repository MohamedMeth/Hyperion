#pragma once
#include <windows.h>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace hyperion::gta {
struct Vertex { std::int16_t coordinates[3]; };
struct Triangle { std::uint16_t vertices[3]; std::uint8_t surface, lighting; };
struct Plane { std::uint8_t bytes[10]; };

struct CollisionData {
    std::byte counts_before_triangles[4];
    std::int16_t count;
    std::byte fields_before_vertices[14];
    const Vertex* vertices;
    const Triangle* triangles;
    Plane* planes;
};

struct CollisionModel {
    std::byte bounds[0x28];
    std::uint8_t slot;
    std::uint8_t flags;
    const CollisionData* data;
};

static_assert(sizeof(void*) == 4 && sizeof(Vertex) == 6 && sizeof(Triangle) == 8);
static_assert(sizeof(Plane) == 10 && offsetof(CollisionData, vertices) == 0x14);
static_assert(offsetof(CollisionData, planes) == 0x1c && offsetof(CollisionModel, data) == 0x2c);

inline constexpr std::uintptr_t set_plane_entry = 0x411660;
inline constexpr std::size_t plane_fields = 9;
using SetPlane = void(__thiscall*)(Plane*, const Vertex*, const Triangle*);
inline const auto set_plane = reinterpret_cast<SetPlane>(set_plane_entry);
using Clock = std::chrono::steady_clock;

void log_line(HANDLE log, const char* line) noexcept;
bool readable(const void* address, std::size_t bytes) noexcept;
long long ns_between(Clock::time_point start, Clock::time_point end);
std::uint16_t x87_control() noexcept;
void set_x87_control(std::uint16_t control) noexcept;

struct WorkerFloatState {
    WorkerFloatState(std::uint16_t control, unsigned mxcsr);
    ~WorkerFloatState();
    const std::uint16_t previous;
    const unsigned previous_mxcsr;
};
}

