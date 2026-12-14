#pragma once

#include "Freya/Core/Passes/MotionBlurPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/FreyaOptions.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    class MotionBlurPassBuilder
    {
      public:
        MotionBlurPassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<FreyaOptions>&         freyaOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /// Builds the pass for scene images of `extent`, one slot per frame.
        skr::Arc<MotionBlurPass> Build(vk::Extent2D  extent,
                                       std::uint32_t frameCount);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<FreyaOptions>         mFreyaOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
