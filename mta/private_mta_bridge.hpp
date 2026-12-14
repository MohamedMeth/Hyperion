#pragma once

#include <cstddef>

namespace hyperion::mta {

enum class PrivateMode { disabled, baseline, shadow, parallel };

struct ChecksumMetrics {
    std::size_t original = 0;
    std::size_t prepared = 0;
    std::size_t mismatches = 0;
    double owner_ms = 0;
    double preparation_ms = 0;
};

struct ResourceDigest {
    unsigned long ulCRC = 0;
    unsigned char md5[16]{};
};

using ResourceCrc = unsigned long (*)(const char*, std::size_t);
using ResourceMd5 = void (*)(const char*, std::size_t, unsigned char*);
using ResourceOriginal = ResourceDigest (*)(const char*);

PrivateMode private_checksum_mode(const char* remote);
void log_mta_resource(const wchar_t* filename, const char* resource, PrivateMode mode, const ChecksumMetrics& metrics);
ResourceDigest evaluate_mta_resource(PrivateMode mode, ChecksumMetrics& metrics, const wchar_t* widePath,
                                     const char* path, ResourceCrc crc, ResourceMd5 md5, ResourceOriginal original);

}
