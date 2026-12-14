#pragma once

#include <windows.h>

namespace hyperion::gta {

// Registers this module's hooks in the caller's MinHook transaction.
bool add_texture_copy(HANDLE log, bool owner_copy = true, bool format_cache = false) noexcept;

// Emits a snapshot on the texture loader owner thread.
void report_texture_copy(const char* phase) noexcept;

}

