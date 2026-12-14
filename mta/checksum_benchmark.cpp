#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <zlib.h>

#include "resource_checksums.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <string_view>

namespace fs = std::filesystem;
using hyperion::mta::Snapshot;
using Clock = std::chrono::steady_clock;

struct Digest {
    unsigned long crc = 0;
    std::array<unsigned char, 16> md5{};
    bool operator==(const Digest&) const = default;
};

class Checksum {
public:
    Checksum()
    {
        if (BCryptOpenAlgorithmProvider(&md5_, BCRYPT_MD5_ALGORITHM, nullptr, 0) < 0)
            throw std::runtime_error("Windows MD5 provider unavailable");
    }

    ~Checksum() { BCryptCloseAlgorithmProvider(md5_, 0); }
    Checksum(const Checksum&) = delete;
    Checksum& operator=(const Checksum&) = delete;

    Digest operator()(Snapshot bytes) const
    {
        Digest result;
        auto* input = reinterpret_cast<unsigned char*>(const_cast<char*>(bytes.data()));
        const auto length = static_cast<ULONG>(bytes.size());
        result.crc = crc32(0, input, length);
        if (BCryptHash(md5_, nullptr, 0, input, length, result.md5.data(), static_cast<ULONG>(result.md5.size())) < 0)
            throw std::runtime_error("Windows MD5 hashing failed");
        return result;
    }

private:
    BCRYPT_ALG_HANDLE md5_{};
};

struct ReferenceChecksum {
    static Digest GenerateChecksumFromBuffer(const char* bytes, unsigned long length)
    {
        return Checksum{}(Snapshot(bytes, length));
    }
};

void verify_known_digests(const Checksum& checksum)
{
    const std::string_view input = "123456789";
    const Digest expected{0xcbf43926, {0x25, 0xf9, 0xe7, 0x94, 0x32, 0x3b, 0x45, 0x38,
                                     0x85, 0xf5, 0x18, 0x1f, 0x1b, 0x62, 0x4d, 0x0b}};
    const Digest empty{0, {0xd4, 0x1d, 0x8c, 0xd9, 0x8f, 0x00, 0xb2, 0x04,
                           0xe9, 0x80, 0x09, 0x98, 0xec, 0xf8, 0x42, 0x7e}};
    if (checksum(input) != expected || checksum({}) != empty ||
        hyperion::mta::OriginalChecksum<ReferenceChecksum>{}(input) != expected)
        throw std::runtime_error("Checksum known-vector verification failed");
}

struct Asset {
    std::vector<char> bytes;
};

std::vector<Asset> read_assets(const fs::path& root)
{
    std::vector<fs::path> paths;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto extension = entry.path().extension().string();
        if (entry.is_regular_file() &&
            (extension == ".dff" || extension == ".txd" || extension == ".col" || extension == ".map"))
            paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());

    constexpr std::uintmax_t maximum_bytes = 128ULL * 1024 * 1024;
    std::uintmax_t total = 0;
    std::vector<Asset> assets;
    for (const auto& path : paths) {
        auto size = fs::file_size(path);
        if (size > maximum_bytes - total)
            throw std::runtime_error("Asset limit exceeded. Choose a smaller resource directory.");
        std::ifstream file(path, std::ios::binary);
        std::vector<char> bytes(static_cast<std::size_t>(size));
        if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) ||
            file.peek() != std::char_traits<char>::eof() || file.bad())
            throw std::runtime_error("Asset changed or could not be read during capture");
        assets.push_back({std::move(bytes)});
        total += size;
    }
    if (assets.size() < 2)
        throw std::runtime_error("Select a directory with at least two .dff, .txd, .col, or .map files");
    return assets;
}

int main(int argc, char** argv)
{
    try {
        if (argc != 2) {
            std::cerr << "Usage: checksum_benchmark <private-resource-directory>\n";
            return 2;
        }

        Checksum checksum;
        verify_known_digests(checksum);
        const auto assets = read_assets(fs::path(argv[1]));
        std::vector<Snapshot> files;
        std::uintmax_t bytes = 0;
        for (const auto& asset : assets) {
            files.emplace_back(asset.bytes);
            bytes += asset.bytes.size();
        }

        hyperion::Scheduler scheduler(4);
        std::vector<Digest> expected;
        std::transform(files.begin(), files.end(), std::back_inserter(expected), std::cref(checksum));
        auto [warmup, verified] = hyperion::mta::prepare_checksums(scheduler, files, checksum);
        if (warmup.outcome != hyperion::Outcome::complete || verified != expected)
            throw std::runtime_error("Parallel checksum warm-up did not match serial results");

        auto serial = [&] {
            const auto start = Clock::now();
            std::vector<Digest> output;
            output.reserve(files.size());
            std::transform(files.begin(), files.end(), std::back_inserter(output), std::cref(checksum));
            const auto elapsed = Clock::now() - start;
            if (output != expected)
                throw std::runtime_error("Serial checksum result changed");
            return elapsed;
        };
        auto parallel = [&] {
            const auto start = Clock::now();
            auto [report, output] = hyperion::mta::prepare_checksums(scheduler, files, checksum);
            const auto elapsed = Clock::now() - start;
            if (report.outcome != hyperion::Outcome::complete || output != expected)
                throw std::runtime_error("Parallel checksum result changed");
            return std::pair{elapsed, report.maximum_concurrency};
        };

        std::cout << "run,files,bytes,serial_ms,parallel_ms,peak_active_tasks\n" << std::fixed << std::setprecision(3);
        for (int run = 1; run <= 12; ++run) {
            Clock::duration serial_elapsed{};
            std::pair<Clock::duration, std::size_t> parallel_result{};
            if (run % 2 == 0) {
                parallel_result = parallel();
                serial_elapsed = serial();
            } else {
                serial_elapsed = serial();
                parallel_result = parallel();
            }
            using Milliseconds = std::chrono::duration<double, std::milli>;
            std::cout << run << ',' << files.size() << ',' << bytes << ',' << Milliseconds(serial_elapsed).count()
                      << ',' << Milliseconds(parallel_result.first).count() << ',' << parallel_result.second << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
