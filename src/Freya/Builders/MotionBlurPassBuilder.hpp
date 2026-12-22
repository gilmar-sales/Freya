#pragma once

#include "Freya/Core/Passes/MotionBlurPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    class MotionBlurPassBuilder
    {
      public:
        MotionBlurPassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<WindowOptions>&        freyaOptions,
            const skr::Arc<EngineOptions>&        engineOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /// Builds the pass for scene images of `extent`, one slot per frame.
        skr::Arc<MotionBlurPass> Build(vk::Extent2D  extent,
                                       std::uint32_t frameCount);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
