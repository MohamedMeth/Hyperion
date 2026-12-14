#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <vector>

namespace hyperion::gta {

struct PreparedMip {
    std::uint32_t offset;
    std::uint32_t bytes;
    std::uint32_t row_bytes;
    std::uint16_t width;
    std::uint16_t height;
};

struct PreparedTexture {
    std::uint32_t native_offset;
    std::uint32_t d3d_format;
    std::uint32_t first_mip;
    std::uint8_t mip_count;
};

struct PreparedTextureDictionary {
    std::shared_ptr<const std::vector<std::byte>> source;
    std::vector<PreparedTexture> textures;
    std::vector<PreparedMip> mips;
};

// This CPU-only worker stage handles one known stock format. The owner still
// checks identity, request generation, RenderWare plugins and device support.
std::optional<PreparedTextureDictionary> prepare_native_texture_dictionary(
    std::shared_ptr<const std::vector<std::byte>> source, std::stop_token stop = {});

}

