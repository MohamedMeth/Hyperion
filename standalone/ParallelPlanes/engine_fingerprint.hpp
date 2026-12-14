#pragma once
#include "optimization_registry.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <vector>
namespace hyperion::gta {
inline bool verified_disk_fingerprint(const wchar_t* game) {
    std::vector<UCHAR> buffer;
    struct FileHash {
        HANDLE file = INVALID_HANDLE_VALUE;
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        ~FileHash() {
            if (hash) BCryptDestroyHash(hash);
            if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        }
    } context;
    context.file = CreateFileW(game, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (context.file == INVALID_HANDLE_VALUE ||
        BCryptOpenAlgorithmProvider(&context.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) return false;
    DWORD size = 0, written = 0;
    if (BCryptGetProperty(context.algorithm, BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&size), sizeof(size), &written, 0) || !size || size > 1048576) return false;
    buffer.resize(size);
    if (BCryptCreateHash(context.algorithm, &context.hash, buffer.data(), size, nullptr, 0, 0)) return false;
    std::array<UCHAR, 32768> block{};
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(context.file, block.data(), static_cast<DWORD>(block.size()), &count, nullptr)) return false;
        if (!count) break;
        if (BCryptHashData(context.hash, block.data(), count, 0)) return false;
    }
    std::array<UCHAR, 32> digest{};
    if (BCryptFinishHash(context.hash, digest.data(), static_cast<ULONG>(digest.size()), 0)) return false;
    constexpr std::wstring_view hex = L"0123456789ABCDEF";
    std::array<wchar_t, 64> value{};
    for (std::size_t i = 0; i < digest.size(); ++i) {
        value[i * 2] = hex[digest[i] >> 4];
        value[i * 2 + 1] = hex[digest[i] & 15];
    }
    return std::wstring_view(value.data(), value.size()) == registry::engine_fingerprint;
}

}
