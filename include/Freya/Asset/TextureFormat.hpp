#pragma once

#include "Freya/Config.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Texel formats accepted by TexturePool::CreateTexture.
     *
     * Block-compressed formats use 4x4 texel blocks. Adding a format (ASTC,
     * ETC2) means one enumerator here and one case in the helpers below; the
     * upload API does not change.
     */
    enum class TextureFormat : std::uint8_t
    {
        Rgba8Unorm, ///< 4 bytes per texel, linear
        R8Unorm,    ///< 1 byte per texel, linear
        Bc5Unorm,   ///< BC5 (two-channel normals), 16 bytes per 4x4 block
        Bc7Unorm,   ///< BC7 (high-quality RGBA), 16 bytes per 4x4 block
        Rgba8Srgb,  ///< 4 bytes per texel, sRGB-encoded color
        Bc7Srgb,    ///< BC7, sRGB-encoded color
    };

    /// How the 8-bit color of an image is encoded.
    enum class TextureColorSpace : std::uint8_t
    {
        Linear, ///< data: normals, roughness, masks, UI
        Srgb,   ///< color: albedo and emissive, filtered in linear light
    };

    /// True for formats the sampler decodes from sRGB.
    [[nodiscard]] constexpr bool IsSrgb(const TextureFormat format)
    {
        return format == TextureFormat::Rgba8Srgb ||
               format == TextureFormat::Bc7Srgb;
    }

    /// True for formats stored in 4x4 blocks.
    [[nodiscard]] constexpr bool IsBlockCompressed(const TextureFormat format)
    {
        return format == TextureFormat::Bc5Unorm ||
               format == TextureFormat::Bc7Unorm ||
               format == TextureFormat::Bc7Srgb;
    }

    /**
     * @brief Byte size of one mip level of @p width x @p height texels.
     *
     * Block-compressed levels are padded to whole 4x4 blocks, so a 1x1 level
     * still takes one block. Uploads must supply exactly this many bytes,
     * laid out row by row in block order.
     */
    [[nodiscard]] constexpr std::uint64_t MipByteSize(
        const TextureFormat format, const std::uint32_t width,
        const std::uint32_t height)
    {
        const std::uint64_t w = width == 0 ? 1 : width;
        const std::uint64_t h = height == 0 ? 1 : height;
        if (IsBlockCompressed(format))
        {
            const std::uint64_t blocksX = (w + 3) / 4;
            const std::uint64_t blocksY = (h + 3) / 4;
            return blocksX * blocksY * 16;
        }
        const std::uint64_t texelBytes =
            format == TextureFormat::R8Unorm ? 1 : 4;
        return w * h * texelBytes;
    }

    /// Number of levels in a full mip chain for the given base size.
    [[nodiscard]] constexpr std::uint32_t FullMipChainLength(
        const std::uint32_t width, const std::uint32_t height)
    {
        std::uint32_t largest = width > height ? width : height;
        std::uint32_t levels  = 1;
        while (largest > 1)
        {
            largest >>= 1;
            ++levels;
        }
        return levels;
    }
} // namespace FREYA_NAMESPACE
