#pragma once

#include "Freya/Core/Upscale/SharpenPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    class SharpenPassBuilder
    {
      public:
        /// shaderRoot is the directory holding the compiled Post/ shaders.
        SharpenPassBuilder(const skr::Arc<Device>& device,
                           const std::string&      shaderRoot,
                           skr::ServiceProvider&   serviceProvider);

        /**
         * @brief Builds the pass over the upscaler outputs.
         * @param inputs     One output-resolution image per frame in flight.
         * @param extent     Output extent (the sharpened image size).
         * @param frameCount Frames in flight.
         */
        [[nodiscard]] skr::Arc<SharpenPass> Build(
            const std::vector<skr::Arc<Image>>& inputs,
            Extent2D                            extent,
            std::uint32_t                       frameCount);

      private:
        skr::Arc<Device>      mDevice;
        std::string           mShaderRoot;
        skr::ServiceProvider& mServiceProvider;
    };

} // namespace FREYA_NAMESPACE
