#pragma once

#include "Freya/Core/Passes/BloomPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{

    class BloomPassBuilder
    {
      public:
        BloomPassBuilder(const skr::Arc<Device>&               device,
                         const skr::Arc<WindowOptions>&        freyaOptions,
                         const skr::Arc<EngineOptions>&        engineOptions,
                         const skr::Arc<skr::ServiceProvider>& serviceProvider);

        skr::Arc<BloomPass> Build(vk::Extent2D fullExtent);

      private:
        vk::RenderPass createRenderPass(bool load) const;

        skr::Arc<Device>               mDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
