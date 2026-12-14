#pragma once
#include <windows.h>

namespace hyperion::gta {
bool add_visibility_probe(HANDLE log, bool skip_empty_lod, bool skip_empty_regular = false) noexcept;
void report_visibility(const char* phase) noexcept;
}

