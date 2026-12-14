#pragma once

#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Builder for shared material descriptor resources.
     */
    class MaterialDescriptorResourcesBuilder
    {
      public:
        MaterialDescriptorResourcesBuilder(
            const skr::Arc<Device>&         device,
            const skr::Arc<PhysicalDevice>& physicalDevice,
            const skr::Arc<skr::Logger<MaterialDescriptorResourcesBuilder>>&
                logger = {}) :
            mDevice(device), mPhysicalDevice(physicalDevice), mLogger(logger)
        {
        }

        skr::Arc<MaterialDescriptorResources> Build();

      private:
        skr::Arc<Device>         mDevice;
        skr::Arc<PhysicalDevice> mPhysicalDevice;
        skr::Arc<skr::Logger<MaterialDescriptorResourcesBuilder>> mLogger;
    };
} // namespace FREYA_NAMESPACE
