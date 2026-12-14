#include "manual_options.hpp"
#include <array>

using hyperion::gta::parse_manual_options;

constexpr bool valid_matrix() {
    for (unsigned mask = 0; mask < 1000; ++mask) {
        std::array<wchar_t, 9> text{L'm', L'a', L'n', L'u', L'a', L'l',
            static_cast<wchar_t>(L'0' + mask / 100), static_cast<wchar_t>(L'0' + (mask / 10) % 10),
            static_cast<wchar_t>(L'0' + mask % 10)};
        if (mask < 100) {
            text[6] = text[7];
            text[7] = text[8];
        }
        auto parsed = parse_manual_options({text.data(), mask < 100 ? 8u : 9u});
        const bool expected = mask > 0 && mask <= 1023 && (!(mask & 4) || (mask & 2));
        if (parsed.has_value() != expected || (parsed && parsed->bits != mask)) return false;
    }
    return true;
}

static_assert(valid_matrix());
static_assert(!parse_manual_options(L"manual1"));
static_assert(!parse_manual_options(L"manual06extra"));
static_assert(!parse_manual_options(L"manual-1"));
static_assert(parse_manual_options(L"manual63")->stencil() == 3);
static_assert(parse_manual_options(L"manual64")->texture_copy());
static_assert(parse_manual_options(L"manual128")->model_stream());
static_assert(parse_manual_options(L"manual256")->animation_pose());
static_assert(!parse_manual_options(L"manual064"));
static_assert(parse_manual_options(L"manual512")->texture_format());
static_assert(parse_manual_options(L"manual1023")->texture_format());
static_assert(!parse_manual_options(L"manual1024"));

int main() { return valid_matrix() ? 0 : 1; }

