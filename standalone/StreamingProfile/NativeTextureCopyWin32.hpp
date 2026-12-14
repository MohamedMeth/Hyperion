#pragma once

#include "NativeTextureCopy.hpp"
#include <windows.h>

namespace hyperion::gta {

inline bool cached_private_destination(void* out, unsigned bytes) noexcept {
    MEMORY_BASIC_INFORMATION page{};
    return VirtualQuery(out, &page, sizeof(page)) == sizeof(page) && page.State == MEM_COMMIT &&
        page.Type == MEM_PRIVATE && page.Protect == PAGE_READWRITE &&
        range_contains(reinterpret_cast<std::uintptr_t>(out), bytes,
            reinterpret_cast<std::uintptr_t>(page.BaseAddress), page.RegionSize);
}

}

