#pragma once
#include <hyperion/scheduler.hpp>

#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace hyperion::mta {

using Snapshot = std::span<const char>;

// Compute is called concurrently. The caller owns the immutable bytes
// through the join and validates the results on the resource owner thread.
template<class Compute>
auto prepare_checksums(Scheduler& scheduler, std::span<const Snapshot> files, const Compute& compute,
                       std::stop_token stop = {})
{
    using Digest = std::invoke_result_t<const Compute&, Snapshot>;
    std::vector<Digest> ordered(files.size());
    std::vector<Task> jobs;
    jobs.reserve(files.size());
    for (std::size_t index = 0; index < files.size(); ++index) {
        jobs.push_back({{}, [&, index](std::stop_token token) {
            if (!token.stop_requested()) {
                ordered[index] = compute(files[index]);
            }
        }});
    }

    auto report = scheduler.run(jobs, stop);
    if (report.outcome != Outcome::complete) {
        ordered.clear();
    }
    return std::pair{std::move(report), std::move(ordered)};
}

// Instantiate in the MTA 1.6 client translation unit as OriginalChecksum<CChecksum>.
// This adapter preserves the upstream buffer checksum implementation and its size limit.
template<class Checksum>
struct OriginalChecksum {
    auto operator()(Snapshot bytes) const
    {
        if (bytes.size() > (std::numeric_limits<unsigned long>::max)()) {
            throw std::length_error("MTA checksum byte count exceeds unsigned long");
        }
        static constexpr char empty = 0;
        const char* data = bytes.empty() ? &empty : bytes.data();
        return Checksum::GenerateChecksumFromBuffer(data, static_cast<unsigned long>(bytes.size()));
    }
};

}
