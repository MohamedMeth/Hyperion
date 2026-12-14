// Proposed local launcher contract for review. The game remains the policy owner.
// No client pointers, arbitrary paths, plugin selection or mutable in-session control.
#pragma once
#include <windows.h>
#include <string>
#ifndef TEST_OBSERVE
#include "CStreamOrder.h"
#endif

namespace StreamSession
{
    inline unsigned Resolve(const std::string& local)
    {
        if (local.size() != 1 || local[0] < '0' || local[0] > '8')
            return 0;
        if (local[0] != '8')
            return static_cast<unsigned>(local[0] - '0');

        // Only explicit local opt-in (8) permits a launch request. Always enable
        // counters on this path so an external observer can distinguish fallbacks.
        wchar_t value[5]{};
        if (GetEnvironmentVariableW(L"HYPERION_STREAM_SESSION", value, 5) != 4 || value[0] != L'v' ||
            value[1] != L'1' || value[2] != L'.' || value[3] < L'0' || value[3] > L'3')
            return 0;
        return 4u + static_cast<unsigned>(value[3] - L'0');
    }
}

// Only launcher-requested adaptive mode uses this admission check. Preserve
// direct developer modes as controls. Never delay publication for a callback.
namespace StreamSession
{
    template <class T>
    class Order final : public CStreamOrder<T>
    {
        bool route{};

    public:
        unsigned bypassed{};
        void Configure(unsigned mode, bool requested = false)
        {
            if (this->stats.calls || bypassed)
                return;
            CStreamOrder<T>::Configure(mode);
            route = requested && mode == 6;
        }

        template <class Less>
        void Sort(std::list<T*>& active, Less less)
        {
            if (route && active.size() >= 4096 && active.size() <= 32768)
            {
                // Check both ends. Ties in dense clusters can hide large changes
                // from adjacent comparisons. Any sampled crossover favors stock.
                auto front = active.begin();
                auto back = active.rbegin();
                for (unsigned i = 0; i < 64; ++i, ++front, ++back)
                {
                    if (less(*back, *front))
                    {
                        ++bypassed;
                        active.sort(less);
                        return;
                    }
                }
            }
            CStreamOrder<T>::Sort(active, less);
        }
    };
}
