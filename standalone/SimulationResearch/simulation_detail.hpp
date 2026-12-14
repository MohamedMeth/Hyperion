#pragma once

#include <cstdint>
#include <windows.h>

namespace simulation_detail {

bool add_hooks() noexcept;
void begin_frame(std::uint32_t ordinal) noexcept;
void end_frame() noexcept;
bool write_header(HANDLE output, std::uint64_t frequency, std::uint32_t pid) noexcept;
bool write_published(HANDLE output, std::uint32_t first_ordinal, std::uint32_t last_ordinal) noexcept;

class AnimationScope {
public:
    AnimationScope(const void* clump, float time, bool on_screen) noexcept;
    ~AnimationScope();
    AnimationScope(const AnimationScope&) = delete;
    AnimationScope& operator=(const AnimationScope&) = delete;
private:
    std::uint32_t previous_ = 0;
    bool active_ = false;
};

class AnimationCacheScope {
public:
    explicit AnimationCacheScope(const void* hierarchy) noexcept;
    ~AnimationCacheScope();
    AnimationCacheScope(const AnimationCacheScope&) = delete;
    AnimationCacheScope& operator=(const AnimationCacheScope&) = delete;
private:
    const void* hierarchy_ = nullptr;
    std::uint32_t previous_ = 0;
};

}
