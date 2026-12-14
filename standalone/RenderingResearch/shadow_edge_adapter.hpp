#pragma once
#include <windows.h>

namespace hyperion::gta {
enum class ShadowEdgeMode { observe, audit, mutate };

// Call within the verified standalone launcher's MinHook installation transaction.
// A failure requires the caller to discard the hook transaction before playing.
bool add_shadow_edges(HANDLE log, ShadowEdgeMode mode) noexcept;
void report_shadow_edges() noexcept;
}

