#pragma once

#include "Freya/Asset/TextureFormat.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Texture structure with image, sampler, and dimensions.
     *
     * @param image   Image reference
     * @param sampler Vulkan sampler handle
     * @param width   Texture width in pixels
     * @param height  Texture height in pixels
     */
    struct Texture
    {
        skr::Arc<Image> image;   ///< Vulkan image and memory (null if external)
        vk::Sampler     sampler; ///< Sampler state (filtering, addressing)
        std::uint32_t   width;   ///< Width in pixels
        std::uint32_t   height;  ///< Height in pixels
        bool external = false;   ///< View/sampler owned elsewhere (e.g. RT)
        vk::ImageView externalView {}; ///< Valid when external
        /// Created by CreateTexture: levels are filled with UploadMip.
        bool          streamed = false;
        TextureFormat format   = TextureFormat::Rgba8Unorm;
        /// Device memory of the owned image (all levels); 0 when external.
        std::uint64_t gpuBytes = 0;
    };

} // namespace FREYA_NAMESPACE