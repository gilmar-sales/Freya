#pragma once

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Passes/ShadowMaskPass.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/FreyaOptions.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    class ShadowMaskPassBuilder
    {
      public:
        ShadowMaskPassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<PhysicalDevice>&       physicalDevice,
            const skr::Arc<Surface>&              surface,
            const skr::Arc<FreyaOptions>&         freyaOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        skr::Arc<ShadowMaskPass> Build(const skr::Arc<SwapChain>& swapChain,
                                       vk::Extent2D               extent);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<PhysicalDevice>       mPhysicalDevice;
        skr::Arc<Surface>              mSurface;
        skr::Arc<FreyaOptions>         mFreyaOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
