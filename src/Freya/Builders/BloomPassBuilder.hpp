#pragma once

#include "Freya/EngineOptions.hpp"
#include "Freya/Core/Passes/BloomPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/WindowOptions.hpp"

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    class ShaderModuleBuilder;

    class BloomPassBuilder
    {
      public:
        BloomPassBuilder(const skr::Arc<Device>&               device,
                         const skr::Arc<PhysicalDevice>&       physicalDevice,
                         const skr::Arc<Surface>&              surface,
                         const skr::Arc<WindowOptions>&         freyaOptions,
                         const skr::Arc<EngineOptions>& engineOptions,
                         const skr::Arc<skr::ServiceProvider>& serviceProvider);

        skr::Arc<BloomPass> Build(const skr::Arc<SwapChain>& swapChain,
                                  const skr::Arc<Image>&     emissiveImage,
                                  vk::Extent2D               fullExtent = {});

      private:
        vk::RenderPass createRenderPass() const;

        skr::Arc<Device>               mDevice;
        skr::Arc<PhysicalDevice>       mPhysicalDevice;
        skr::Arc<Surface>              mSurface;
        skr::Arc<WindowOptions>         mWindowOptions;
        skr::Arc<EngineOptions> mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
