#pragma once

#include <array>
#include <cstdint>

namespace hyperion::gta {

inline constexpr unsigned dxt1 = 0x31545844;
inline constexpr unsigned dxt3 = 0x33545844;

struct TextureFormatContext {
    std::uintptr_t provider;
    std::uintptr_t device;
    unsigned adapter;
    unsigned device_type;
    unsigned adapter_format;

    bool operator==(const TextureFormatContext&) const = default;
};

class TextureFormatMemo {
public:
    template<class Stock>
    bool supports(TextureFormatContext context, unsigned format, Stock stock, bool& hit) noexcept {
        hit = false;
        if (querying_) return stock(format);
        if (context != context_) {
            context_ = context;
            supported_ = {};
        }
        if (!context.provider || !context.device || (format != dxt1 && format != dxt3)) {
            return stock(format);
        }
        auto& known = supported_[format == dxt1 ? 0 : 1];
        if (known) {
            hit = true;
            return true;
        }
        querying_ = true;
        const bool supported = stock(format);
        querying_ = false;
        if (supported) known = true;
        return supported;
    }

private:
    TextureFormatContext context_{};
    std::array<bool, 2> supported_{};
    bool querying_{};
};

}
