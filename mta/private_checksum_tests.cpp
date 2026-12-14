#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "private_mta_module.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

struct TestChecksum {
    unsigned long ulCRC{};
    unsigned long md5{};
    bool operator==(const TestChecksum&) const = default;
};

void check(bool condition, const char* reason)
{
    if (!condition)
        throw std::runtime_error(reason);
}

int main()
{
    using namespace hyperion::mta;
    try
    {
        const auto file = std::filesystem::temp_directory_path() /
                          (L"hyperion-private-checksum-" + std::to_wstring(GetCurrentProcessId()) + L".bin");
        struct Cleanup {
            std::filesystem::path path;
            ~Cleanup()
            {
                std::error_code ignored;
                std::filesystem::remove(path, ignored);
            }
        } cleanup{file};
        std::vector<char> bytes(minimum_snapshot_bytes, 'A');
        bytes.back() = 'Z';
        {
            std::ofstream out(file, std::ios::binary);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            check(out.good(), "could not create checksum fixture");
        }

        {
            ReadOnlyFile pinned(file.c_str());
            check(pinned.snapshot() == bytes, "incorrect pinned snapshot");
            HANDLE writer = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            const auto error = GetLastError();
            if (writer != INVALID_HANDLE_VALUE)
                CloseHandle(writer);
            check(writer == INVALID_HANDLE_VALUE && error == ERROR_SHARING_VIOLATION, "writer was not excluded");
        }

        SetEnvironmentVariableW(L"HYPERION_MTA_CHECKSUM", L"parallel");
        check(private_checksum_mode(nullptr) == PrivateMode::disabled, "missing address accepted");
        check(private_checksum_mode("192.0.2.1") == PrivateMode::disabled, "non-loopback accepted");
        check(private_checksum_mode("127.0.0.1:22003") == PrivateMode::disabled, "ambiguous endpoint accepted");
        check(private_checksum_mode("127.0.0.1") == PrivateMode::parallel, "loopback was rejected");
        SetEnvironmentVariableW(L"HYPERION_MTA_CHECKSUM", nullptr);
        check(private_checksum_mode("127.0.0.1") == PrivateMode::disabled, "local default was not disabled");

        auto crc = [](std::span<const char> data) { return static_cast<unsigned long>(data.size()); };
        bool corrupt = false;
        auto md5 = [&](std::span<const char> data, unsigned long& out) { out = corrupt ? 0 : data.back(); };
        const TestChecksum expected{static_cast<unsigned long>(bytes.size()), 'Z'};
        auto original = [=] { return expected; };
        ChecksumMetrics metrics;
        check(evaluate_resource_checksum<TestChecksum>(PrivateMode::parallel, metrics, file.c_str(), crc, md5, original) == expected,
              "parallel result differed");
        check(metrics.prepared == 1 && metrics.original == 0, "unexpected optimized call counts");
        check(evaluate_resource_checksum<TestChecksum>(PrivateMode::shadow, metrics, file.c_str(), crc, md5, original) == expected,
              "shadow result differed");
        check(metrics.prepared == 2 && metrics.original == 1 && !metrics.mismatches, "unexpected shadow call counts");
        corrupt = true;
        check(evaluate_resource_checksum<TestChecksum>(PrivateMode::shadow, metrics, file.c_str(), crc, md5, original) == expected,
              "shadow did not preserve original output");
        check(metrics.mismatches == 1, "shadow mismatch was not recorded");
        check(evaluate_resource_checksum<TestChecksum>(PrivateMode::parallel, metrics, file.c_str(), crc, md5, original) == expected,
              "shadow mismatch did not quarantine later parallel calls");

        ChecksumMetrics bridge_metrics;
        const auto bridge_result = evaluate_mta_resource(PrivateMode::shadow, bridge_metrics, file.c_str(), "fixture",
            [](const char*, std::size_t length) { return static_cast<unsigned long>(length); },
            [](const char* data, std::size_t length, unsigned char* output) { output[0] = data[length - 1]; },
            [](const char*) {
                ResourceDigest stock{};
                stock.ulCRC = static_cast<unsigned long>(minimum_snapshot_bytes);
                stock.md5[0] = 'Z';
                return stock;
            });
        check(bridge_result.ulCRC == expected.ulCRC && bridge_result.md5[0] == 'Z' &&
              bridge_metrics.prepared == 1 && bridge_metrics.mismatches == 0, "C++17 bridge contract differed");

        hyperion::Scheduler scheduler(2);
        auto fail = [](std::span<const char>, unsigned long&) { throw std::runtime_error("test failure"); };
        check(!split_checksum<TestChecksum>(scheduler, bytes, crc, fail), "worker error yielded a checksum");
        check(!split_checksum<TestChecksum>(scheduler, std::span<const char>{}, crc, md5), "empty buffer entered the optimization");
        std::cout << "Private checksum tests passed (snapshot, lock, loopback gate, equivalence, fallback, and quarantine).\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
