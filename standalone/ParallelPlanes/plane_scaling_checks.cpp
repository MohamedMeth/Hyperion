#define NOMINMAX
#include "collision_engine.hpp"
#include "worker_capacity.hpp"
#include <hyperion/scheduler.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <float.h>
#include <fstream>
#include <iterator>
#include <latch>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>
#include <xmmintrin.h>

using namespace hyperion;
using namespace hyperion::gta;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

unsigned value_at(const std::vector<unsigned char>& bytes, std::size_t index) {
    unsigned result;
    std::memcpy(&result, bytes.data() + index, sizeof(result));
    return result;
}

class VerifiedPlaneKernel {
public:
    explicit VerifiedPlaneKernel(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        require(static_cast<bool>(file), "could not open local stock code fixture");
        std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(file), {}};
        require(bytes.size() == 1342, "unexpected local stock code fixture size");
        constexpr std::array<unsigned char, 32> expected = {0x23, 0x37, 0x6c, 0x3f, 0x22, 0x55, 0xb1, 0xee,
            0x44, 0x4e, 0xde, 0x02, 0x76, 0x7c, 0x59, 0x32, 0xbb, 0x2b, 0x9b, 0xa8, 0x94, 0x24, 0x63, 0x79,
            0x56, 0xcc, 0xa4, 0x87, 0x1e, 0xf9, 0x81, 0x56};
        BCRYPT_ALG_HANDLE sha = nullptr;
        require(BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0, "cannot open SHA-256");
        std::array<unsigned char, 32> actual{};
        const auto hash_result = BCryptHash(sha, nullptr, 0, bytes.data(), static_cast<ULONG>(bytes.size()),
            actual.data(), static_cast<ULONG>(actual.size()));
        BCryptCloseAlgorithmProvider(sha, 0);
        require(hash_result == 0 && expected == actual, "local stock code fixture hash mismatch");
        const auto code_size = value_at(bytes, 0);
        const auto relocations = value_at(bytes, 4);
        require(8 + code_size + 8 * relocations == bytes.size(), "local stock code fixture layout mismatch");
        memory_ = static_cast<std::byte*>(VirtualAlloc(nullptr, code_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        require(memory_ != nullptr, "could not reserve local code fixture");
        std::memcpy(memory_, bytes.data() + 8, code_size);
        for (unsigned i = 0; i < relocations; ++i) {
            const auto record = 8 + code_size + i * 8;
            const auto patch = value_at(bytes, record);
            const auto target = reinterpret_cast<std::uintptr_t>(memory_ + value_at(bytes, record + 4));
            std::memcpy(memory_ + patch, &target, sizeof(target));
        }
        DWORD prior = 0;
        if (!VirtualProtect(memory_, code_size, PAGE_EXECUTE_READ, &prior) ||
            !FlushInstructionCache(GetCurrentProcess(), memory_, code_size)) {
            VirtualFree(memory_, 0, MEM_RELEASE);
            throw std::runtime_error("could not seal local code fixture");
        }
    }

    ~VerifiedPlaneKernel() { VirtualFree(memory_, 0, MEM_RELEASE); }
    VerifiedPlaneKernel(const VerifiedPlaneKernel&) = delete;
    VerifiedPlaneKernel& operator=(const VerifiedPlaneKernel&) = delete;
    SetPlane function() const { return reinterpret_cast<SetPlane>(memory_); }

private:
    std::byte* memory_ = nullptr;
};

struct Mesh { std::vector<Vertex> vertices; std::vector<Triangle> triangles; };

std::vector<Mesh> read_meshes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    const auto read = [&](void* destination, std::size_t bytes) {
        require(static_cast<bool>(file.read(static_cast<char*>(destination), bytes)), "truncated stock mesh input");
    };
    unsigned count = 0;
    read(&count, sizeof(count));
    require(count >= 24 && count <= 5000, "unsupported mesh count");
    std::vector<Mesh> meshes(count);
    for (auto& mesh : meshes) {
        std::array<unsigned, 2> sizes{};
        read(sizes.data(), sizeof(sizes));
        require(sizes[0] > 0 && sizes[0] <= 2048 && sizes[1] >= 96 && sizes[1] <= 1024, "invalid mesh sizes");
        mesh.vertices.resize(sizes[0]);
        mesh.triangles.resize(sizes[1]);
        read(mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex));
        read(mesh.triangles.data(), mesh.triangles.size() * sizeof(Triangle));
        for (const auto& triangle : mesh.triangles)
            for (auto index : triangle.vertices)
                require(index < mesh.vertices.size(), "invalid mesh vertex index");
    }
    require(file.peek() == EOF, "unexpected trailing mesh bytes");
    return meshes;
}

struct Batch {
    std::vector<const Mesh*> meshes;
    std::vector<std::size_t> starts;
    std::vector<Plane> output;
    std::vector<Plane> reference;
};

Batch make_batch(const std::vector<Mesh>& meshes, std::size_t start, std::size_t triangles, SetPlane kernel) {
    Batch batch;
    batch.starts.push_back(0);
    while (batch.starts.back() < triangles) {
        const auto& mesh = meshes[(start + batch.meshes.size()) % meshes.size()];
        batch.meshes.push_back(&mesh);
        batch.starts.push_back(std::min(triangles, batch.starts.back() + mesh.triangles.size()));
    }
    batch.output.resize(triangles);
    batch.reference.resize(triangles);
    for (std::size_t m = 0; m < batch.meshes.size(); ++m) {
        const auto* mesh = batch.meshes[m];
        for (auto at = batch.starts[m]; at < batch.starts[m + 1]; ++at)
            kernel(&batch.reference[at], mesh->vertices.data(), &mesh->triangles[at - batch.starts[m]]);
    }
    return batch;
}

struct Sample {
    long long ns = 0;
    unsigned long long cycles = 0;
    std::size_t peak = 0;
};

Sample run(Scheduler& scheduler, SetPlane kernel, Batch& batch, unsigned width, unsigned control, unsigned mxcsr,
    bool audit = true, std::atomic<unsigned>* active = nullptr) {
    std::array<Task, 4> tasks;
    std::array<ULONG64, 4> cycles{};
    const auto started = Clock::now();
    for (unsigned part = 0; part < width; ++part) {
        tasks[part].execute = [&, part](std::stop_token stop) {
            thread_local const bool lowered = SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL) != FALSE;
            require(lowered && !stop.stop_requested(), "stock kernel fixture worker unavailable");
            const auto prior = _control87(0, 0);
            _control87(control, _MCW_PC | _MCW_RC | _MCW_EM);
            const auto prior_simd = _mm_getcsr();
            _mm_setcsr(mxcsr);
            ULONG64 first = 0, last = 0;
            const bool measured = QueryThreadCycleTime(GetCurrentThread(), &first) != FALSE;
            const auto begin = batch.output.size() * part / width;
            const auto end = batch.output.size() * (part + 1) / width;
            if (active) active->fetch_add(1, std::memory_order_relaxed);
            for (std::size_t m = 0; m < batch.meshes.size(); ++m) {
                const auto* mesh = batch.meshes[m];
                for (auto at = std::max(begin, batch.starts[m]); at < std::min(end, batch.starts[m + 1]); ++at)
                    kernel(&batch.output[at], mesh->vertices.data(), &mesh->triangles[at - batch.starts[m]]);
            }
            if (active) active->fetch_sub(1, std::memory_order_relaxed);
            if (measured && QueryThreadCycleTime(GetCurrentThread(), &last) && last >= first) cycles[part] = last - first;
            _control87(prior, _MCW_PC | _MCW_RC | _MCW_EM);
            _mm_setcsr(prior_simd);
        };
    }
    const auto execution = scheduler.run(std::span(tasks.data(), width));
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - started).count();
    require(execution.outcome == Outcome::complete, "stock kernel scheduler failed");
    if (audit) {
        for (std::size_t i = 0; i < batch.output.size(); ++i)
            require(std::memcmp(batch.output[i].bytes, batch.reference[i].bytes, plane_fields) == 0,
                "parallel result differs from serial stock bytes");
    }
    Sample sample{elapsed, 0, execution.maximum_concurrency};
    for (auto value : cycles) sample.cycles += value;
    return sample;
}

Sample run_owner(SetPlane kernel, Batch& batch) {
    ULONG64 before = 0, after = 0;
    const bool have_before = QueryThreadCycleTime(GetCurrentThread(), &before) != FALSE;
    const auto started = Clock::now();
    for (std::size_t m = 0; m < batch.meshes.size(); ++m) {
        const auto* mesh = batch.meshes[m];
        for (auto at = batch.starts[m]; at < batch.starts[m + 1]; ++at)
            kernel(&batch.output[at], mesh->vertices.data(), &mesh->triangles[at - batch.starts[m]]);
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - started).count();
    const bool measured = have_before && QueryThreadCycleTime(GetCurrentThread(), &after) && after >= before;
    return {elapsed, measured ? after - before : 0, 0};
}

void measure_owner(const std::vector<Mesh>& meshes, SetPlane kernel, unsigned control, unsigned mxcsr) {
    auto worker_batch = make_batch(meshes, 780, 8302, kernel);
    auto owner_batch = make_batch(meshes, 231, 550, kernel);
    constexpr std::size_t owner_samples = 4000;
    constexpr std::array widths{0u, 2u, 3u};
    std::array<std::vector<Sample>, widths.size()> samples, overlapped;
    std::array<std::size_t, widths.size()> worker_runs{};
    for (std::size_t trial = 0; trial < 3; ++trial) {
        for (std::size_t position = 0; position < widths.size(); ++position) {
            const auto at = (trial + position) % widths.size();
            const auto width = widths[at];
            std::atomic<unsigned> active{0};
            std::atomic<bool> failed{false};
            std::latch warmed(1);
            std::jthread coordinator;
            samples[at].reserve(3 * owner_samples);
            overlapped[at].reserve(3 * owner_samples);
            if (width) {
                coordinator = std::jthread([&](std::stop_token stop) {
                    try {
                        require(SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL) != FALSE,
                            "cannot lower coordinator priority");
                        Scheduler workers(width);
                        run(workers, kernel, worker_batch, width, control, mxcsr);
                        warmed.count_down();
                        while (!stop.stop_requested()) {
                            run(workers, kernel, worker_batch, width, control, mxcsr, false, &active);
                            ++worker_runs[at];
                        }
                    } catch (...) {
                        // A warm-up failure releases the owner just as a normal setup would.
                        if (!warmed.try_wait()) warmed.count_down();
                        failed.store(true, std::memory_order_relaxed);
                    }
                });
                warmed.wait();
            }
            for (std::size_t i = 0; i < owner_samples; ++i) {
                const auto before = active.load(std::memory_order_relaxed);
                auto sample = run_owner(kernel, owner_batch);
                samples[at].push_back(sample);
                if (before || active.load(std::memory_order_relaxed)) overlapped[at].push_back(sample);
            }
            if (coordinator.joinable()) {
                coordinator.request_stop();
                coordinator.join();
            }
            require(!failed.load(std::memory_order_relaxed), "owner-contention coordinator failed");
            for (std::size_t i = 0; i < owner_batch.output.size(); ++i) {
                require(std::memcmp(owner_batch.output[i].bytes, owner_batch.reference[i].bytes, plane_fields) == 0,
                    "owner result differs alongside workers");
            }
            if (width) {
                for (std::size_t i = 0; i < worker_batch.output.size(); ++i) {
                    require(std::memcmp(worker_batch.output[i].bytes, worker_batch.reference[i].bytes, plane_fields) == 0,
                        "worker result differs alongside the owner");
                }
            }
        }
    }
    const auto percentile = [](std::size_t count, std::size_t percent) {
        return (count * percent + 99) / 100 - 1;
    };
    for (std::size_t i = 0; i < widths.size(); ++i) {
        auto& series = samples[i];
        auto& overlap = overlapped[i];
        std::ranges::sort(series, {}, &Sample::ns);
        std::ranges::sort(overlap, {}, &Sample::ns);
        std::vector<unsigned long long> owner_cycles;
        for (auto sample : series) if (sample.cycles) owner_cycles.push_back(sample.cycles);
        std::ranges::sort(owner_cycles);
        std::printf("owner_triangles=550 background_triangles=8302 workers=%u p50_ns=%lld p95_ns=%lld p99_ns=%lld "
            "owner_cycles_p50=%llu overlap_endpoints=%zu/%zu overlapped_p95_ns=%lld background_batches=%zu\n",
            widths[i], series[percentile(series.size(), 50)].ns, series[percentile(series.size(), 95)].ns,
            series[percentile(series.size(), 99)].ns,
            owner_cycles.empty() ? 0 : owner_cycles[percentile(owner_cycles.size(), 50)], overlap.size(), series.size(),
            overlap.empty() ? 0 : overlap[percentile(overlap.size(), 95)].ns, worker_runs[i]);
    }
}

void measure(const std::vector<Mesh>& meshes, SetPlane kernel, std::array<std::unique_ptr<Scheduler>, 4>& schedulers,
    std::size_t size, unsigned control, unsigned mxcsr) {
    constexpr unsigned fixture_count = 11;
    constexpr unsigned repeats = 84;
    std::array<Batch, fixture_count> batches;
    for (unsigned i = 0; i < fixture_count; ++i) batches[i] = make_batch(meshes, 235u * i + 89u, size, kernel);
    std::array<std::vector<Sample>, 4> samples;
    for (unsigned i = 0; i < repeats + 4; ++i) {
        for (unsigned position = 0; position < schedulers.size(); ++position) {
            const auto at = (i + position) % schedulers.size();
            const auto sample = run(*schedulers[at], kernel, batches[i % fixture_count],
                static_cast<unsigned>(at + 1), control, mxcsr);
            if (i >= 4) samples[at].push_back(sample);
        }
    }
    for (std::size_t i = 0; i < samples.size(); ++i) {
        auto& series = samples[i];
        std::ranges::sort(series, {}, &Sample::ns);
        std::vector<unsigned long long> cycle_values;
        unsigned full = 0;
        for (auto sample : series) {
            cycle_values.push_back(sample.cycles);
            if (sample.peak == i + 1) ++full;
        }
        std::ranges::sort(cycle_values);
        std::printf("triangles=%zu workers=%zu p50_ns=%lld p95_ns=%lld worker_cycles_p50=%llu full_concurrency=%u/%u\n",
            size, i + 1, series[repeats / 2].ns, series[(repeats * 95 + 99) / 100 - 1].ns,
            cycle_values[repeats / 2], full, repeats);
    }
}

}

int wmain(int argc, wchar_t** argv) {
    try {
        const bool owner_contention = argc == 3 && std::wstring_view(argv[2]) == L"--owner-contention";
        require(argc == 2 || owner_contention, "pass a local fixture directory and optionally --owner-contention");
        const std::filesystem::path directory = argv[1];
        const VerifiedPlaneKernel kernel(directory / "plane-kernel.bin");
        const auto meshes = read_meshes(directory / "plane-meshes.bin");
        const auto host = query_worker_capacity();
        std::printf("host=%s groups=%u eligible_physical=%zu eligible_logical=%u meshes=%zu\n", capacity_status(host.status),
            host.system_groups, host.physical_cores, host.eligible_logical, meshes.size());
        require(host.status == WorkerCapacityStatus::verified && host.system_groups == 1 && host.physical_cores >= 8,
            "needs eight verified physical cores in one group for four-worker evidence");
        const auto control = _control87(0, 0);
        const auto mxcsr = _mm_getcsr() & ~0x3fu;
        if (owner_contention) {
            measure_owner(meshes, kernel.function(), control, mxcsr);
        } else {
            std::array<std::unique_ptr<Scheduler>, 4> schedulers;
            for (std::size_t i = 0; i < schedulers.size(); ++i) schedulers[i] = std::make_unique<Scheduler>(i + 1);
            for (const unsigned count : {550u, 1295u, 3072u, 6144u, 8302u, 12288u}) {
                measure(meshes, kernel.function(), schedulers, count, control, mxcsr);
            }
            std::puts("All widths reproduced the nine stock bytes for every tested triangle.");
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
