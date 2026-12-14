#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "NativeTextureCopyAdapter.hpp"
#include "NativeTextureCopyWin32.hpp"
#include "TextureFormatMemo.hpp"

#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <intrin.h>

namespace hyperion::gta {
namespace {
using Convert = bool(__cdecl*)(void*, int);
using Texture = void*(__cdecl*)(void*);
using Format = int(__cdecl*)(unsigned);
using Read = unsigned(__cdecl*)(void*, void*, unsigned);
constexpr std::uintptr_t image_base = 0x400000;
constexpr std::uintptr_t model_sectors = 0x8e4ccc;
constexpr unsigned texture_first = 20000;
constexpr unsigned texture_end = 25000;
constexpr unsigned model_stride = 20;
constexpr unsigned sector_bytes = 2048;
constexpr unsigned max_texture_sectors = 8192;

Convert stock_convert;
Texture stock_texture;
Read stock_read;
Format stock_format;
bool memo_enabled;
HANDLE telemetry = INVALID_HANDLE_VALUE;
std::atomic<DWORD> owner{};
std::atomic<bool> owner_changed{};

struct Input {
    std::uintptr_t start;
    unsigned bytes;
};

thread_local Input input{};
thread_local void* texture_stream{};
thread_local TextureFormatMemo* active_formats{};
thread_local bool in_owned_texture{};
std::uint64_t format_hits{};
std::uint64_t format_queries{};
std::uint64_t copied{};
std::uint64_t copied_bytes{};
std::uint64_t fallback{};
bool owner_change_reported{};

template<class T>
struct Restore {
    Restore(T& slot, T replacement) noexcept
        : previous(slot), value(slot) { value = replacement; }
    ~Restore() { value = previous; }

    T previous;
    T& value;
};

bool verified_image() noexcept {
    wchar_t path[MAX_PATH]{}, expected[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    const auto expected_length = GetEnvironmentVariableW(
        L"HYPERION_GTA_EXE", expected, static_cast<DWORD>(std::size(expected)));
    constexpr wchar_t suffix[] = L"\\POC\\Parallel-GTA-Test\\gta_sa.exe";
    constexpr auto suffix_length = std::size(suffix) - 1;
    return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == image_base &&
        length >= suffix_length && length < std::size(path) && length == expected_length &&
        _wcsicmp(path, expected) == 0 && _wcsicmp(path + length - suffix_length, suffix) == 0;
}

bool image_range(std::uintptr_t address, std::size_t size) noexcept {
    MEMORY_BASIC_INFORMATION range{};
    return VirtualQuery(reinterpret_cast<const void*>(address), &range, sizeof(range)) == sizeof(range) &&
        range.State == MEM_COMMIT && reinterpret_cast<std::uintptr_t>(range.AllocationBase) == image_base &&
        (range.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0 &&
        range_contains(address, size, reinterpret_cast<std::uintptr_t>(range.BaseAddress), range.RegionSize);
}

bool matches(std::uintptr_t address, const auto& expected) noexcept {
    return image_range(address, expected.size()) &&
        std::memcmp(reinterpret_cast<const void*>(address), expected.data(), expected.size()) == 0;
}

template<class Fn>
bool add(std::uintptr_t address, Fn detour, Fn& stock) noexcept {
    return MH_CreateHook(reinterpret_cast<void*>(address), reinterpret_cast<void*>(detour),
        reinterpret_cast<void**>(&stock)) == MH_OK;
}

bool __cdecl convert_hook(void* buffer, int id) {
    auto clear = Restore(input, Input{});
    auto clear_memo = Restore(active_formats, static_cast<TextureFormatMemo*>(nullptr));
    if (!buffer || static_cast<unsigned>(id) < texture_first ||
        static_cast<unsigned>(id) >= texture_end) {
        return stock_convert(buffer, id);
    }

    const auto self = GetCurrentThreadId();
    DWORD empty = 0;
    owner.compare_exchange_strong(empty, self);
    if (owner.load() != self) {
        owner_changed.store(true);
        return stock_convert(buffer, id);
    }
    if (owner_changed.load()) {
        if (!owner_change_reported) {
            report_texture_copy("owner_changed");
            owner_change_reported = true;
        }
        return stock_convert(buffer, id);
    }

    unsigned sectors;
    const auto offset = model_sectors + model_stride * static_cast<unsigned>(id);
    std::memcpy(&sectors, reinterpret_cast<const void*>(offset), sizeof(sectors));
    if (sectors != 0 && sectors <= max_texture_sectors) {
        input = {reinterpret_cast<std::uintptr_t>(buffer), sectors * sector_bytes};
        if (memo_enabled) {
            TextureFormatMemo formats;
            auto activate = Restore(active_formats, &formats);
            return stock_convert(buffer, id);
        }
    }
    return stock_convert(buffer, id);
}

void* __cdecl texture_hook(void* stream) {
    const bool outer = texture_stream == nullptr;
    auto active = Restore(texture_stream, input.start ? stream : nullptr);
    bool memo_scope = false;
    if (active_formats && outer && stream && input.start) {
        std::uint32_t type;
        std::array<std::uint32_t, 3> memory;
        std::memcpy(&type, stream, sizeof(type));
        if (type == 3) {
            std::memcpy(memory.data(), static_cast<const unsigned char*>(stream) + 12, sizeof(memory));
            memo_scope = memory[2] == input.start && memory[1] == input.bytes && memory[0] < input.bytes;
        }
    }
    auto enter = Restore(in_owned_texture, memo_scope);
    return stock_texture(stream);
}

int __cdecl format_hook(unsigned format) {
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (!active_formats || !in_owned_texture || owner_changed.load() ||
        (format != dxt1 && format != dxt3) || (caller != 0x4cd8b7 && caller != 0x4cd1df)) {
        return stock_format(format);
    }

    const TextureFormatContext context{
        *reinterpret_cast<const volatile std::uintptr_t*>(0xc97c20),
        *reinterpret_cast<const volatile std::uintptr_t*>(0xc97c28),
        *reinterpret_cast<const volatile unsigned*>(0xc97c24),
        *reinterpret_cast<const volatile unsigned*>(0x8e2428),
        *reinterpret_cast<const volatile unsigned*>(0xc9bef0)
    };
    bool hit;
    const bool result = active_formats->supports(context, format, stock_format, hit);
    if (hit) {
        ++format_hits;
        if (format_hits == 1 || format_hits % 4096 == 0) report_texture_copy("live");
    } else {
        ++format_queries;
        if (format_queries == 1) report_texture_copy("stock_query");
    }
    return result ? 1 : 0;
}

void note_fallback() noexcept {
    ++fallback;
    if (fallback == 1 || fallback % 256 == 0) {
        report_texture_copy("fallback");
    }
}

unsigned __cdecl stream_hook(void* stream, void* out, unsigned bytes) {
    if (!stream || stream != texture_stream || !input.start ||
        bytes < min_native_copy || bytes > max_native_copy || owner_changed.load()) {
        return stock_read(stream, out, bytes);
    }

    std::uint32_t type;
    std::memcpy(&type, stream, sizeof(type));
    if (type != 3) {
        note_fallback();
        return stock_read(stream, out, bytes);
    }

    std::array<std::uint32_t, 3> memory;
    std::memcpy(memory.data(), static_cast<const unsigned char*>(stream) + 12, sizeof(memory));
    const auto copy = owned_texture_stream_copy(input.start, input.bytes,
        memory[2], memory[1], memory[0], reinterpret_cast<std::uintptr_t>(out),
        reinterpret_cast<std::uintptr_t>(stream), bytes);
    if (!copy || !cached_private_destination(out, bytes)) {
        note_fallback();
        return stock_read(stream, out, bytes);
    }

    apply_memory_stream_copy(stream, out, bytes, *copy);
    ++copied;
    copied_bytes += bytes;
    if (copied == 1 || copied % 256 == 0) {
        report_texture_copy("live");
    }
    return bytes;
}
}

void report_texture_copy(const char* phase) noexcept {
    if (!phase || telemetry == INVALID_HANDLE_VALUE || owner.load() != GetCurrentThreadId()) {
        return;
    }
    char message[256];
    int length = sprintf_s(message,
        "texture_copy phase=%s copied=%llu copied_bytes=%llu fallback=%llu owner_changed=%u\n",
        phase, copied, copied_bytes, fallback, static_cast<unsigned>(owner_changed.load()));
    if (length > 0) {
        DWORD written;
        WriteFile(telemetry, message, static_cast<DWORD>(length), &written, nullptr);
    }
    if (memo_enabled) {
        length = sprintf_s(message, "texture_format_cache phase=%s hits=%llu stock_queries=%llu\n",
            phase, format_hits, format_queries);
        if (length > 0) {
            DWORD written;
            WriteFile(telemetry, message, static_cast<DWORD>(length), &written, nullptr);
        }
    }
}

bool add_texture_copy(HANDLE log, bool owner_copy, bool format_cache) noexcept {
    constexpr std::array<std::uint8_t, 8> convert{0x83,0xec,0x20,0x8b,0x4c,0x24,0x24,0x53};
    constexpr std::array<std::uint8_t, 9> sectors{0x8b,0x83,0xcc,0x4c,0x8e,0x00,0x6a,0x03,0xc1};
    constexpr std::array<std::uint8_t, 8> texture{0x83,0xec,0x18,0x56,0x8b,0x74,0x24,0x20};
    constexpr std::array<std::uint8_t, 8> read{0x83,0xec,0x08,0x53,0x8b,0x5c,0x24,0x10};
    constexpr std::array<std::uint8_t, 4> memory_jump{0x76,0xca,0x7e,0x00};
    constexpr std::array<std::uint8_t, 10> memory_bounds{0x8b,0x43,0x10,0x8b,0x53,0x0c,0x8b,0x6c,0x24,0x24};
    constexpr std::array<std::uint8_t, 13> memory_fields{0x8b,0x73,0x14,0x8b,0x7b,0x0c,0x8b,0xcd,0x03,0xf7,0x8b,0x7c,0x24};
    constexpr std::array<std::uint8_t, 12> memory_cursor{0x8b,0x43,0x0c,0x5f,0x03,0xc5,0x5e,0x89,0x43,0x0c,0x8b,0xc5};
    constexpr std::array<std::uint8_t, 51> format_query{
        0xa1,0xf0,0xbe,0xc9,0x00,0x8b,0x0d,0x20,0x7c,0xc9,0x00,0x8b,0x11,0x56,
        0x8b,0x74,0x24,0x08,0x56,0x6a,0x03,0x6a,0x00,0x50,0xa1,0x28,0x24,0x8e,
        0x00,0x50,0xa1,0x24,0x7c,0xc9,0x00,0x50,0x51,0xff,0x52,0x28,0x33,0xc9,
        0x85,0xc0,0x0f,0x9d,0xc1,0x5e,0x8b,0xc1,0xc3,
    };
    constexpr std::array<std::uint8_t, 17> format_reader_caller{
        0x55,0xe8,0x29,0xe5,0xff,0xff,0x83,0xc4,0x04,0x85,0xc0,0x0f,0x84,0x08,
        0x05,0x00,0x00,
    };
    constexpr std::array<std::uint8_t, 25> format_allocator_caller{
        0x55,0xc7,0x44,0x24,0x20,0x01,0x00,0x00,0x00,0xe8,0x01,0xec,0xff,0xff,
        0x83,0xc4,0x04,0x85,0xc0,0x0f,0x85,0x1e,0xff,0xff,0xff,
    };
    constexpr std::array<std::uint8_t, 11> format_reader_registration{
        0xc7,0x84,0x24,0xd4,0x00,0x00,0x00,0x20,0xd8,0x4c,0x00,
    };
    constexpr auto first_sector = model_sectors + model_stride * texture_first;
    constexpr auto sector_span = (texture_end - texture_first - 1) * model_stride + sizeof(unsigned);

    if ((!owner_copy && !format_cache) || !log || log == INVALID_HANDLE_VALUE || !verified_image() || !image_range(first_sector, sector_span) ||
        !matches(0x40c6b0, convert) || !matches(0x40c6cc, sectors) || !matches(0x730e60, texture) ||
        !matches(0x7ec9d0, read) || !matches(0x7ecb24, memory_jump) || !matches(0x7eca76, memory_bounds) ||
        !matches(0x7ecaa8, memory_fields) || !matches(0x7ecac4, memory_cursor)) {
        return false;
    }

    if (format_cache &&
        (!image_range(0xc97c20, 3 * sizeof(unsigned)) || !image_range(0x8e2428, sizeof(unsigned)) ||
         !image_range(0xc9bef0, sizeof(unsigned)) ||
         !matches(0x4cbde0, format_query) || !matches(0x4cd8b1, format_reader_caller) ||
         !matches(0x4cd1d1, format_allocator_caller) || !matches(0x7f74d0, format_reader_registration))) {
        return false;
    }

    const bool registered = add(0x40c6b0, convert_hook, stock_convert) &&
        add(0x730e60, texture_hook, stock_texture) &&
        (!owner_copy || add(0x7ec9d0, stream_hook, stock_read)) &&
        (!format_cache || add(0x4cbde0, format_hook, stock_format));
    if (registered) {
        telemetry = log;
        memo_enabled = format_cache;
    }
    return registered;
}

}

