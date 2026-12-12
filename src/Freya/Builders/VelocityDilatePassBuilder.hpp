#pragma once

#include "Freya/Core/Upscale/VelocityDilatePass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <string>

namespace FREYA_NAMESPACE
{
    class VelocityDilatePassBuilder
    {
      public:
        /// shaderRoot is the directory holding the compiled Post/ shaders.
        VelocityDilatePassBuilder(const skr::Arc<Device>& device,
                                  const std::string&      shaderRoot,
                                  skr::ServiceProvider&   serviceProvider);

        /// Builds one RG16F output per frame in flight at the render extent.
        [[nodiscard]] skr::Arc<VelocityDilatePass> Build(
            Extent2D      renderExtent,
            std::uint32_t frameCount);

      private:
        skr::Arc<Device>      mDevice;
        std::string           mShaderRoot;
        skr::ServiceProvider& mServiceProvider;
    };

} // namespace FREYA_NAMESPACE
