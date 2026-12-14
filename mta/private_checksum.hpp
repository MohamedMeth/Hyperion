#pragma once

#include <windows.h>
#include <hyperion/scheduler.hpp>

#include <array>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace hyperion::mta {

inline constexpr std::size_t minimum_snapshot_bytes = 256 * 1024;
inline constexpr std::size_t maximum_snapshot_bytes = 32 * 1024 * 1024;

class ReadOnlyFile {
public:
    explicit ReadOnlyFile(const wchar_t* path)
        : handle_(CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {}

    ~ReadOnlyFile()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }

    ReadOnlyFile(const ReadOnlyFile&) = delete;
    ReadOnlyFile& operator=(const ReadOnlyFile&) = delete;

    [[nodiscard]] std::optional<std::vector<char>> snapshot() const
    {
        LARGE_INTEGER length{};
        if (handle_ == INVALID_HANDLE_VALUE || GetFileType(handle_) != FILE_TYPE_DISK ||
            !GetFileSizeEx(handle_, &length) ||
            length.QuadPart < static_cast<LONGLONG>(minimum_snapshot_bytes) ||
            length.QuadPart > static_cast<LONGLONG>(maximum_snapshot_bytes))
            return std::nullopt;

        std::vector<char> bytes(static_cast<std::size_t>(length.QuadPart));
        std::size_t offset = 0;
        while (offset != bytes.size())
        {
            DWORD read = 0;
            if (!ReadFile(handle_, bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset), &read, nullptr) || !read)
                return std::nullopt;
            offset += read;
        }
        return bytes;
    }

private:
    HANDLE handle_;
};

template<class Checksum, class Crc, class Md5>
std::optional<Checksum> split_checksum(Scheduler& scheduler, std::span<const char> bytes, Crc crc, Md5 md5)
{
    if (bytes.size() < minimum_snapshot_bytes || bytes.size() > maximum_snapshot_bytes)
        return std::nullopt;

    Checksum result{};
    std::array<Task, 2> tasks{{
        {{}, [&](std::stop_token) { result.ulCRC = crc(bytes); }},
        {{}, [&](std::stop_token) { md5(bytes, result.md5); }},
    }};
    if (scheduler.run(tasks).outcome != Outcome::complete)
        return std::nullopt;
    return result;
}

}
