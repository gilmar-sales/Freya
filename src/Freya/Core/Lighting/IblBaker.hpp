#pragma once

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

#include <Skirnir/Skirnir.hpp>

#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Bakes the specular environment cube on the GPU: the equirect is
     * resampled into a mipmapped cube, which is then GGX prefiltered with one
     * roughness step per mip.
     */
    class IblBaker
    {
      public:
        IblBaker(const skr::Arc<Device>&               device,
                 const skr::Arc<skr::ServiceProvider>& serviceProvider,
                 const std::string&                    shaderRoot);

        /// A cube map with a full mip chain, black and ready to sample.
        [[nodiscard]] skr::Arc<Image> CreateEmpty(std::uint32_t faceSize);

        /// Bakes @p equirect into @p target (from CreateEmpty), which the GPU
        /// must not be using.
        /// @param equirect sampled image in SHADER_READ_ONLY_OPTIMAL.
        void Bake(const skr::Arc<Image>& equirect,
                  const skr::Arc<Image>& target, std::uint32_t faceSize);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
        std::string                    mShaderRoot;
    };

} // namespace FREYA_NAMESPACE
