#pragma once
#include <windows.h>

namespace hyperion::gta {
bool add_frame_pacing(HANDLE log, bool sleep, unsigned guard_us = 500,
    bool include_visibility_probe = true) noexcept;
void report_frame_pacing(const char* phase) noexcept;
}
