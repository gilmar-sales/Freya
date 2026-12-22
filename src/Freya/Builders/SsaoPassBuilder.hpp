#pragma once

#include "Freya/Core/Passes/SsaoPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    class SsaoPassBuilder
    {
      public:
        SsaoPassBuilder(const skr::Arc<Device>&               device,
                        const skr::Arc<PhysicalDevice>&       physicalDevice,
                        const skr::Arc<Surface>&              surface,
                        const skr::Arc<WindowOptions>&        freyaOptions,
                        const skr::Arc<EngineOptions>&        engineOptions,
                        const skr::Arc<skr::ServiceProvider>& serviceProvider);

        skr::Arc<SsaoPass> Build(const skr::Arc<SwapChain>& swapChain,
                                 vk::Extent2D               extent = {});

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<PhysicalDevice>       mPhysicalDevice;
        skr::Arc<Surface>              mSurface;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
