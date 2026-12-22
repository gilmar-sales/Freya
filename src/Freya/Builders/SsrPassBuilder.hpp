#pragma once

#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Core/Passes/SsrPass.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

#include <vector>

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    class SsrPassBuilder
    {
      public:
        SsrPassBuilder(const skr::Arc<Device>&               device,
                       const skr::Arc<WindowOptions>&        freyaOptions,
                       const skr::Arc<EngineOptions>&        engineOptions,
                       const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /**
         * @brief Builds the pass for a render extent.
         *
         * @param lightingSetLayout Layout of the deferred lighting set (set 0
         *        of the trace).
         * @param sceneImages The scene colour image of each frame in flight,
         *        read by the trace and blended by the apply.
         * @param renderExtent Extent of the scene images.
         */
        skr::Arc<SsrPass> Build(vk::DescriptorSetLayout lightingSetLayout,
                                const std::vector<skr::Arc<Image>>& sceneImages,
                                vk::Extent2D renderExtent);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
