#pragma once
#include "private_checksum.hpp"
#include "private_mta_bridge.hpp"

#include <chrono>
#include <cstring>
#include <cwchar>
#include <exception>

namespace hyperion::mta {

template<class Checksum, class Crc, class Md5, class Original>
Checksum evaluate_resource_checksum(PrivateMode mode, ChecksumMetrics& metrics, const wchar_t* file,
                                    Crc crc, Md5 md5, Original original)
{
    if (mode == PrivateMode::disabled)
        return original();

    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    auto finish = [&](Checksum result) {
        metrics.owner_ms += std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        return result;
    };
    // Accessed only by the MTA resource owner thread. A mismatch disables the
    // optimization until this test client's next process start.
    static bool quarantined = false;
    if (!quarantined && (mode == PrivateMode::shadow || mode == PrivateMode::parallel))
    {
        const auto prepare_start = Clock::now();
        std::optional<Checksum> prepared;
        ReadOnlyFile snapshot_file(file);
        try
        {
            if (auto bytes = snapshot_file.snapshot())
            {
                static Scheduler scheduler(2);
                prepared = split_checksum<Checksum>(scheduler, *bytes, crc, md5);
            }
        }
        catch (const std::exception&)
        {
            // The stock path still owns the validation and mismatch response.
        }

        if (prepared)
        {
            ++metrics.prepared;
            metrics.preparation_ms += std::chrono::duration<double, std::milli>(Clock::now() - prepare_start).count();
            if (mode == PrivateMode::parallel)
                return finish(*prepared);

            ++metrics.original;
            auto expected = original();
            if (*prepared != expected)
            {
                quarantined = true;
                ++metrics.mismatches;
            }
            return finish(expected);
        }
    }

    ++metrics.original;
    return finish(original());
}

}
