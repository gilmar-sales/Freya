#pragma once

/**
 * @file ImpostorProcessing.hpp
 * @brief CPU resolve, dilation and mips of baked impostor atlases. Internal.
 */

#include "Freya/Asset/ImpostorBaker.hpp"

#include <cstdint>
#include <span>

namespace FREYA_NAMESPACE
{
    /// Alpha value whose coverage is preserved across mip levels.
    inline constexpr std::uint8_t kImpostorAlphaCutoff = 128;

    /// Levels of a frame: down to 4x4 texels.
    [[nodiscard]] std::uint32_t ImpostorMipCount(std::uint32_t frameSize);

    /**
     * @brief Turn the supersampled render into the final mip chains.
     *
     * The inputs are (gridSize * frameSize * supersample)^2 RGBA8 images in
     * the atlas channel layout, with albedo alpha 255 on covered samples and
     * 0 elsewhere. Each frame is processed on its own.
     */
    [[nodiscard]] ImpostorPixels ProcessImpostorAtlas(
        std::span<const std::uint8_t> albedo,
        std::span<const std::uint8_t> normalDepth,
        std::span<const std::uint8_t> material, std::uint32_t gridSize,
        std::uint32_t frameSize, std::uint32_t supersample);

} // namespace FREYA_NAMESPACE
