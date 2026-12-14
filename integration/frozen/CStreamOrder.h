// Experimental native ordering for the MTA owner. No engine access from callbacks.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <list>
#include <vector>
#include <windows.h>

template <class T>
class CStreamOrder
{
    using List = std::list<T*>;
    using Key = std::uint64_t;

public:
    enum class Mode
    {
        Stock,
        Compact,
        Adaptive,
        Shadow
    };
    struct Sample
    {
        unsigned id{}, count{};
        DWORD    owner{}, worker{};
        LONGLONG begin{}, submitted{}, started{}, finished{}, end{};
        bool     accepted{};
    };
    struct Stats
    {
        unsigned           calls{}, ordered{}, stock{}, compact{}, sent{}, consumed{}, late{}, busy{}, skipped{}, compared{}, mismatches{}, shadowUsed{};
        unsigned           completed{}, peak{};
        unsigned long long cycles{}, elapsed{}, acceptedItems{}, workerElapsed{};
        Sample             last;
    } stats;

private:
    static LONGLONG Counter()
    {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        return now.QuadPart;
    }
    struct Job
    {
        std::atomic<bool> ready{true};
        std::vector<Key>  keys;
        Sample            sample;
        // Pre-allocated before submission. This is the only object visible to the callback.
        static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) noexcept
        {
            Job& job = *static_cast<Job*>(context);
            if (job.sample.id)
            {
                job.sample.worker = GetCurrentThreadId();
                job.sample.started = Counter();
            }
            std::sort(job.keys.begin(), job.keys.end());
            if (job.sample.id)
                job.sample.finished = Counter();
            job.ready.store(true, std::memory_order_release);
        }
    };

    Job                                  job;
    PTP_WORK                             work{};
    std::vector<typename List::iterator> nodes;
    std::vector<Key>                     keys;
    unsigned int                         cooldown{};
    unsigned int                         misses{};
    Mode                                 mode{Mode::Stock};
    bool                                 trace{};
    bool                                 pending{};
    LONGLONG                             ownerBegin{}, ownerEnd{};
    bool                                 accepted{};

    // The owner alone reads a completed interval, after the callback publishes it.
    // Discarded intervals are still measured but never re-used as sorting results.
    void Harvest()
    {
        if (!pending || !job.ready.load(std::memory_order_acquire))
            return;
        stats.last = job.sample;
        stats.last.end = ownerEnd;
        stats.last.accepted = accepted;
        stats.workerElapsed += stats.last.finished - stats.last.started;
        ++stats.completed;
        pending = false;
    }
    bool tried{};

    void RejectOutstanding()
    {
        // Includes discarded submissions after a malformed suffix. Every issued
        // prefix must count towards the same bounded miss/backoff policy.
        ++stats.late;
        if (++misses >= 2)
        {
            cooldown = 60;
            misses = 0;
        }
    }

    bool EnsureWorker()
    {
        if (!tried)
        {
            tried = true;
            SYSTEM_INFO sys{};
            GetSystemInfo(&sys);
            if (sys.dwNumberOfProcessors >= 4)
                work = CreateThreadpoolWork(&Job::Run, &job, nullptr);
        }
        return work != nullptr;
    }

public:
    CStreamOrder() = default;

    // Configure once per manager lifetime. An active queue must never change policy mid-pulse.
    void Configure(int option)
    {
        if (stats.calls || option < 0 || option > 7)
            return;
        mode = static_cast<Mode>(option & 3);
        trace = (option & 4) != 0;
    }
    bool     Enabled() const { return mode != Mode::Stock || trace; }
    bool     Metrics() const { return trace; }
    unsigned Policy() const { return static_cast<unsigned>(mode); }
    void     Drain()
    {
        if (work)
        {
            WaitForThreadpoolWorkCallbacks(work, FALSE);
            Harvest();
            CloseThreadpoolWork(work);
            work = nullptr;
        }
    }
    CStreamOrder(const CStreamOrder&) = delete;
    CStreamOrder& operator=(const CStreamOrder&) = delete;
    ~CStreamOrder() { Drain(); }

    template <class Less>
    void Sort(List& active, Less less)
    {
        unsigned long long startCycles{};
        if (trace)
        {
            Harvest();
            ownerBegin = Counter();
            QueryThreadCycleTime(GetCurrentThread(), &startCycles);
            stats.peak = (std::max)(stats.peak, static_cast<unsigned>(active.size()));
        }
        ++stats.calls;
        if (mode == Mode::Stock)
        {
            ++stats.stock;
            active.sort(less);
        }
        else if (mode == Mode::Shadow)
        {
            // Use a private list of node references. The stock sort is the sole publisher.
            // Bound this diagnostic allocation just like the candidate snapshot.
            if (active.size() > 32768)
            {
                ++stats.stock;
                active.sort(less);
            }
            else
            {
                try
                {
                    List probe(active);
                    Candidate(probe, less);
                    active.sort(less);
                    ++stats.compared;
                    if (probe != active)
                        ++stats.mismatches;
                }
                catch (const std::bad_alloc&)
                {
                    ++stats.stock;
                    active.sort(less);
                }
            }
        }
        else
            Candidate(active, less);
        if (trace)
        {
            unsigned long long endCycles{};
            if (QueryThreadCycleTime(GetCurrentThread(), &endCycles) && startCycles && endCycles >= startCycles)
                stats.cycles += endCycles - startCycles;
            const auto now = Counter();
            stats.elapsed += now - ownerBegin;
            if (pending && !ownerEnd)
                ownerEnd = now;
            Harvest();
        }
    }

private:
    // The producer must finish every owner distance update first, including side effects.
    template <class Less>
    void Candidate(List& active, Less less)
    {
        const auto n = active.size();
        auto       original = [&]()
        {
            ++stats.stock;
            active.sort(less);
        };
        if (n < 2)
            return;
        if (n > 32768)
            return original();
        bool  ordered = true;
        float prev = 0;
        // No speculative early return on NaN or non-canonical squared distances.
        for (T* element : active)
        {
            const float   x = element->GetExpDistance();
            std::uint32_t bits;
            std::memcpy(&bits, &x, sizeof(bits));
            if (bits >= 0x7f800000u || (bits && bits < 0x00800000u))
                return original();
            if (x < prev)
            {
                ordered = false;
                break;
            }
            prev = x;
        }
        if (ordered)
        {
            ++stats.ordered;
            return;
        }
        if (n < 128)
            return original();
        const auto split = n / 3;
        bool       prepared = false;
        bool       issued = false;
        const bool want = (mode == Mode::Adaptive || mode == Mode::Shadow) && n >= 4096;
        try
        {
            nodes.resize(n);
            keys.resize(n);
            if (want && cooldown)
            {
                --cooldown;
                ++stats.skipped;
            }
            else if (want && EnsureWorker())
            {
                if (job.ready.load(std::memory_order_acquire))
                {
                    if (trace)
                        Harvest();
                    job.keys.resize(split);
                    prepared = true;
                }
                else
                    ++stats.busy;
            }
        }
        catch (const std::bad_alloc&)
        {
            return original();
        }
        std::size_t i = 0;
        for (auto it = active.begin(); it != active.end(); ++it, ++i)
        {
            const float   x = (*it)->GetExpDistance();
            std::uint32_t bits;
            std::memcpy(&bits, &x, sizeof(bits));
            if (bits >= 0x7f800000u || (bits && bits < 0x00800000u))
            {
                if (issued)
                    RejectOutstanding();
                return original();
            }
            // Non-negative finite binary32 values sort by representation. Low bits
            // record list order, retaining stable ties even for identical distances.
            keys[i] = (Key(bits) << 32) | i;
            nodes[i] = it;
            if (prepared && i + 1 == split)
            {
                std::copy_n(keys.begin(), split, job.keys.begin());
                if (trace)
                {
                    job.sample = {};
                    job.sample.id = stats.sent + 1;
                    job.sample.count = static_cast<unsigned>(split);
                    job.sample.owner = GetCurrentThreadId();
                    job.sample.begin = ownerBegin;
                    ownerEnd = 0;
                    pending = true;
                    accepted = false;
                    job.sample.submitted = Counter();
                }
                job.ready.store(false, std::memory_order_relaxed);
                SubmitThreadpoolWork(work);
                issued = true;
                ++stats.sent;
            }
        }

        ++stats.compact;
        if (issued)
        {
            std::sort(keys.begin() + split, keys.end());
            if (job.ready.load(std::memory_order_acquire))
            {
                // No re-entry into the engine until all original list nodes are re-linked.
                std::size_t a = 0, b = split;
                while (a < split || b < n)
                {
                    const Key k = b == n || (a < split && job.keys[a] < keys[b]) ? job.keys[a++] : keys[b++];
                    active.splice(active.end(), active, nodes[static_cast<std::uint32_t>(k)]);
                }
                misses = 0;
                accepted = true;
                if (mode == Mode::Shadow)
                    ++stats.shadowUsed;
                else
                {
                    ++stats.consumed;
                    stats.acceptedItems += split;
                }
                return;
            }
            // A late callback owns only its private numeric copy. Never consume it later.
            RejectOutstanding();
            std::sort(keys.begin(), keys.begin() + split);
            std::size_t a = 0, b = split;
            while (a < split || b < n)
            {
                const Key k = b == n || (a < split && keys[a] < keys[b]) ? keys[a++] : keys[b++];
                active.splice(active.end(), active, nodes[static_cast<std::uint32_t>(k)]);
            }
            return;
        }
        std::sort(keys.begin(), keys.end());
        for (const Key k : keys)
            active.splice(active.end(), active, nodes[static_cast<std::uint32_t>(k)]);
    }
};
