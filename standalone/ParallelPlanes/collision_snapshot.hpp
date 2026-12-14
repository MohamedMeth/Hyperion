#pragma once

#include "collision_engine.hpp"
#include <algorithm>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace hyperion::gta {

inline constexpr std::size_t max_snapshot_triangles = 1024;
inline constexpr std::size_t max_snapshot_vertices = 2048;
inline constexpr std::size_t max_snapshot_meshes_per_slot = 64;

class PrefetchedMesh {
public:
    static std::shared_ptr<PrefetchedMesh> capture(std::uintptr_t key, std::uint16_t x87, unsigned mxcsr,
        std::span<const Vertex> source_vertices, std::span<const Triangle> source_triangles);

    const std::uintptr_t key;
    const std::uint16_t x87;
    const unsigned mxcsr;
    const std::span<const Vertex> vertices;
    const std::span<const Triangle> triangles;
    const unsigned allocation_bytes;
    Clock::time_point ready{};
    unsigned priority = 0;
    mutable bool used = false;

    std::span<Plane> planes() noexcept { return planes_; }
    std::span<const Plane> planes() const noexcept { return planes_; }

private:
    PrefetchedMesh(std::uintptr_t address, std::uint16_t float_control, unsigned simd_control,
        std::span<const Vertex> copied_vertices, std::span<const Triangle> copied_triangles,
        std::span<Plane> output, unsigned allocated) noexcept
        : key(address), x87(float_control), mxcsr(simd_control), vertices(copied_vertices), triangles(copied_triangles),
          allocation_bytes(allocated), planes_(output) {}

    const std::span<Plane> planes_;
};

inline std::shared_ptr<PrefetchedMesh> PrefetchedMesh::capture(std::uintptr_t key, std::uint16_t x87, unsigned mxcsr,
    std::span<const Vertex> source_vertices, std::span<const Triangle> source_triangles) {
    static_assert(std::is_trivially_destructible_v<PrefetchedMesh> && std::is_trivially_destructible_v<Vertex> &&
        std::is_trivially_destructible_v<Triangle> && std::is_trivially_destructible_v<Plane>);
    if (source_vertices.empty() || source_vertices.size() > max_snapshot_vertices ||
        source_triangles.empty() || source_triangles.size() > max_snapshot_triangles) {
        throw std::invalid_argument("collision snapshot dimensions are out of bounds");
    }

    const auto align_up = [](std::size_t offset, std::size_t alignment) noexcept {
        return (offset + alignment - 1) & ~(alignment - 1);
    };
    constexpr auto alignment = (std::max)({alignof(PrefetchedMesh), alignof(Vertex), alignof(Triangle), alignof(Plane)});
    constexpr auto vertices_offset = align_up(sizeof(PrefetchedMesh), alignof(Vertex));
    const auto triangles_offset = align_up(vertices_offset + source_vertices.size_bytes(), alignof(Triangle));
    const auto planes_offset = align_up(triangles_offset + source_triangles.size_bytes(), alignof(Plane));
    const auto data_bytes = planes_offset + source_triangles.size() * sizeof(Plane);
    const auto allocation_bytes = data_bytes + alignment - 1;
    auto storage = std::make_shared_for_overwrite<std::byte[]>(allocation_bytes);
    void* aligned = storage.get();
    auto available = allocation_bytes;
    if (!std::align(alignment, data_bytes, aligned, available)) {
        throw std::bad_alloc{};
    }
    auto* base = static_cast<std::byte*>(aligned);
    auto* vertices = reinterpret_cast<Vertex*>(base + vertices_offset);
    auto* triangles = reinterpret_cast<Triangle*>(base + triangles_offset);
    auto* planes = reinterpret_cast<Plane*>(base + planes_offset);
    std::uninitialized_copy_n(source_vertices.begin(), source_vertices.size(), vertices);
    std::uninitialized_copy_n(source_triangles.begin(), source_triangles.size(), triangles);
    // Workers fill the plane fields before publication. The stock padding byte is never consumed.
    std::uninitialized_default_construct_n(planes, source_triangles.size());
    auto* mesh = ::new (base) PrefetchedMesh(key, x87, mxcsr, {vertices, source_vertices.size()},
        {triangles, source_triangles.size()}, {planes, source_triangles.size()}, static_cast<unsigned>(allocation_bytes));
    return {std::move(storage), mesh};
}

}
