#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "collision_snapshot.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using namespace hyperion::gta;

namespace {

void require(bool condition, const char* description) {
    if (!condition) {
        throw std::runtime_error(description);
    }
}

void check_layout() {
    std::vector<Vertex> vertices(max_snapshot_vertices);
    std::vector<Triangle> triangles(max_snapshot_triangles);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        vertices[i].coordinates[2] = static_cast<std::int16_t>(i);
    }
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        triangles[i] = {{0, static_cast<std::uint16_t>(i), static_cast<std::uint16_t>(i + 1)}, 2, 3};
    }
    auto mesh = PrefetchedMesh::capture(123, 0x37f, 0x1f80, vertices, triangles);
    require(mesh->key == 123 && mesh->x87 == 0x37f && mesh->mxcsr == 0x1f80, "metadata changed");
    require(mesh->vertices.size() == vertices.size() && mesh->triangles.size() == triangles.size() &&
        mesh->planes().size() == triangles.size(), "snapshot dimensions changed");
    require(std::memcmp(mesh->vertices.data(), vertices.data(), mesh->vertices.size_bytes()) == 0 &&
        std::memcmp(mesh->triangles.data(), triangles.data(), mesh->triangles.size_bytes()) == 0, "capture changed bytes");
    require(mesh->allocation_bytes >= sizeof(PrefetchedMesh) + mesh->vertices.size_bytes() +
        mesh->triangles.size_bytes() + mesh->planes().size_bytes(), "cache accounting omits retained data");
    vertices.back().coordinates[2] = -7;
    triangles.back().lighting = 0;
    require(mesh->vertices.back().coordinates[2] == static_cast<std::int16_t>(vertices.size() - 1) &&
        mesh->triangles.back().lighting == 3, "snapshot references mutable source");
    {
        const auto fill = [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                std::memset(mesh->planes()[i].bytes, static_cast<int>(i % 255), plane_fields);
            }
        };
        std::jthread first(fill, 0, triangles.size() / 2);
        std::jthread second(fill, triangles.size() / 2, triangles.size());
    }
    std::weak_ptr<const PrefetchedMesh> weak = mesh;
    std::shared_ptr<const PrefetchedMesh> published = mesh;
    mesh.reset();
    for (std::size_t i = 0; i < published->planes().size(); ++i) {
        const auto& plane = published->planes()[i];
        require(std::all_of(std::begin(plane.bytes), std::begin(plane.bytes) + plane_fields,
            [i](auto byte) { return byte == i % 255; }), "parallel result bytes differ after publication");
    }
    published.reset();
    require(weak.expired(), "cache reference leaked snapshot backing");
    bool rejected = false;
    try {
        static_cast<void>(PrefetchedMesh::capture(1, 0, 0, {}, triangles));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "invalid snapshot accepted");
}

// Mirrors the earlier production layout for an optional isolated timing comparison.
struct SplitSnapshot {
    std::uintptr_t key;
    std::uint16_t x87;
    unsigned mxcsr;
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<Plane> planes;
    Clock::time_point ready;
    unsigned priority = 0;
    mutable bool used = false;
};

std::span<Plane> plane_storage(SplitSnapshot& mesh) {
    mesh.planes.resize(mesh.triangles.size());
    return mesh.planes;
}

std::span<Plane> plane_storage(PrefetchedMesh& mesh) { return mesh.planes(); }

template<class Capture>
long long measure(Capture capture, bool with_results, unsigned& checksum) {
    using Snapshot = decltype(capture(0, std::span<const Vertex>{}, std::span<const Triangle>{}));
    constexpr std::array counts = {std::pair{84, 100}, std::pair{137, 208}, std::pair{370, 455},
        std::pair{450, 512}, std::pair{1050, 768}, std::pair{2048, 1024}};
    std::vector<Vertex> vertices(max_snapshot_vertices, Vertex{{4, 5, 6}});
    std::vector<Triangle> triangles(max_snapshot_triangles, Triangle{{0, 1, 2}, 3, 4});
    std::array<Snapshot, 128> ready;
    constexpr std::size_t iterations = 12000;
    const auto start = Clock::now();
    for (std::size_t i = 0; i < iterations; ++i) {
        const auto [vertex_count, triangle_count] = counts[i % counts.size()];
        auto mesh = capture(i, std::span(vertices).first(vertex_count), std::span(triangles).first(triangle_count));
        if (with_results) {
            for (auto& plane : plane_storage(*mesh)) {
                std::memset(plane.bytes, 3, plane_fields);
            }
        }
        checksum += mesh->triangles.back().surface + static_cast<unsigned>(mesh->key);
        ready[i % ready.size()] = std::move(mesh);
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count() / iterations;
}

void benchmark() {
    unsigned old_checksum = 0;
    unsigned new_checksum = 0;
    const auto split = [](std::uintptr_t index, std::span<const Vertex> vertices, std::span<const Triangle> triangles) {
        auto mesh = std::make_shared<SplitSnapshot>();
        mesh->key = index;
        mesh->x87 = 0x37f;
        mesh->mxcsr = 0x1f80;
        mesh->triangles.assign(triangles.begin(), triangles.end());
        mesh->vertices.assign(vertices.begin(), vertices.end());
        return mesh;
    };
    const auto pack = [](std::uintptr_t index, std::span<const Vertex> vertices, std::span<const Triangle> triangles) {
        return PrefetchedMesh::capture(index, 0x37f, 0x1f80, vertices, triangles);
    };
    for (const bool with_results : {false, true}) {
        std::array<long long, 17> old_times{}, new_times{};
        for (std::size_t trial = 0; trial < old_times.size(); ++trial) {
            if (trial % 2 != 0) {
                new_times[trial] = measure(pack, with_results, new_checksum);
                old_times[trial] = measure(split, with_results, old_checksum);
            } else {
                old_times[trial] = measure(split, with_results, old_checksum);
                new_times[trial] = measure(pack, with_results, new_checksum);
            }
        }
        std::ranges::sort(old_times);
        std::ranges::sort(new_times);
        const auto median = old_times.size() / 2;
        std::printf("%s median_ns/mesh split=%lld packed=%lld (17 alternating trials x 12000, checksum %u)\n",
            with_results ? "capture and plane-buffer writes" : "capture and retain",
            old_times[median], new_times[median], new_checksum);
    }
    require(old_checksum == new_checksum, "benchmark workloads produced different checksums");
}

}

int main(int argc, char**) {
    try {
        check_layout();
        std::puts("Packed snapshot dimensions, immutable bytes, worker ranges, accounting and ownership passed.");
        if (argc > 1) {
            benchmark();
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
