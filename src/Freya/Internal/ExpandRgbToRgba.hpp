#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Freya/Config.hpp"

namespace FREYA_NAMESPACE::detail
{
    /**
     * @brief Expands tightly packed 8-bit RGB texels to RGBA with opaque
     * alpha. 24-bit formats are not guaranteed to be supported by Vulkan, so
     * they are never used for images.
     */
    inline std::vector<std::uint8_t> ExpandRgbToRgba(
        const std::span<const std::uint8_t> rgb)
    {
        const auto                texels = rgb.size() / 3;
        std::vector<std::uint8_t> rgba(texels * 4);
        for (std::size_t i = 0; i < texels; ++i)
        {
            rgba[i * 4 + 0] = rgb[i * 3 + 0];
            rgba[i * 4 + 1] = rgb[i * 3 + 1];
            rgba[i * 4 + 2] = rgb[i * 3 + 2];
            rgba[i * 4 + 3] = 255;
        }
        return rgba;
    }
} // namespace FREYA_NAMESPACE::detail
