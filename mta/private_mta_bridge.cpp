#include "private_mta_module.hpp"

#include <cstdio>
#include <iomanip>
#include <locale>
#include <sstream>

namespace hyperion::mta {
namespace {

struct Checksum : ResourceDigest {
    bool operator==(const Checksum& other) const
    {
        return ulCRC == other.ulCRC && std::memcmp(md5, other.md5, sizeof md5) == 0;
    }
};

}

PrivateMode private_checksum_mode(const char* remote)
{
    if (!remote || std::strcmp(remote, "127.0.0.1") != 0)
        return PrivateMode::disabled;

    wchar_t value[16]{};
    DWORD count = GetEnvironmentVariableW(L"HYPERION_MTA_CHECKSUM", value, 16);
    if (count == 0 || count >= 16)
        return PrivateMode::disabled;
    if (std::wcscmp(value, L"baseline") == 0)
        return PrivateMode::baseline;
    if (std::wcscmp(value, L"shadow") == 0)
        return PrivateMode::shadow;
    if (std::wcscmp(value, L"parallel") == 0)
        return PrivateMode::parallel;
    return PrivateMode::disabled;
}

void log_mta_resource(const wchar_t* filename, const char* resource, PrivateMode mode, const ChecksumMetrics& metrics)
{
    try
    {
        std::ostringstream line;
        line.imbue(std::locale::classic());
        line << "[Hyperion] resource=" << resource << " mode=" << static_cast<int>(mode)
             << " original=" << metrics.original << " prepared=" << metrics.prepared
             << " mismatches=" << metrics.mismatches << std::fixed << std::setprecision(3)
             << " owner_ms=" << metrics.owner_ms << " prep_ms=" << metrics.preparation_ms << '\n';
        const auto message = line.str();
        std::FILE* file = nullptr;
        if (_wfopen_s(&file, filename, L"a") == 0)
        {
            std::fputs(message.c_str(), file);
            std::fclose(file);
        }
    }
    catch (const std::exception&)
    {
        // Diagnostics must never interrupt the resource owner.
    }
}

ResourceDigest evaluate_mta_resource(PrivateMode mode, ChecksumMetrics& metrics, const wchar_t* widePath,
                                     const char* path, ResourceCrc crc, ResourceMd5 md5, ResourceOriginal original)
{
    return evaluate_resource_checksum<Checksum>(mode, metrics, widePath,
        [=](std::span<const char> data) { return crc(data.data(), data.size()); },
        [=](std::span<const char> data, unsigned char (&out)[16]) { md5(data.data(), data.size(), out); },
        [=] { return Checksum{original(path)}; });
}

}
