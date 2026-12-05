#include "Freya/Builders/PhysicalDeviceBuilder.hpp"

#include "Freya/Core/Vulkan/Instance.hpp"

namespace FREYA_NAMESPACE
{

    skr::Arc<PhysicalDevice> PhysicalDeviceBuilder::Build() const
    {
        mLogger->Assert(mInstance != nullptr && mInstance->Get(),
                        "Could not build 'fra::PhysicalDevice' with an invalid "
                        "fra::Instance");

        // Must not be static: VkPhysicalDevice handles are tied to the
        // VkInstance that enumerated them. Caching across Instance rebuilds
        // (e.g. sequential FreyaGpuTests) causes commonparent VUIDs / SIGSEGV.
        const auto physicalDevices =
            mInstance->Get().enumeratePhysicalDevices();

        vk::PhysicalDevice physicalDevice;

        for (const auto deviceType : mPhysicalDeviceTypePriorities)
        {
            bool found = false;

            for (auto& item : physicalDevices)
            {

                if (const auto properties = item.getProperties();
                    deviceType == properties.deviceType)
                {
                    physicalDevice = item;
                    found          = true;
                    break;
                }
            }

            if (found)
                break;
        }

        mLogger->Assert(physicalDevice, "Could not select physical device.");

        auto properties = physicalDevice.getProperties();

        mLogger->LogTrace("Building 'fra::PhysicalDevice':");
        mLogger->LogTrace("\tName: {}", properties.deviceName.data());
        mLogger->LogTrace("\tType: {}", to_string(properties.deviceType));
        mLogger->LogTrace("\tDriver version: {}.{}.{}",
                          VK_API_VERSION_MAJOR(properties.driverVersion),
                          VK_API_VERSION_MINOR(properties.driverVersion),
                          VK_API_VERSION_PATCH(properties.driverVersion));

        auto fraPhysicalDevice = skr::MakeArc<PhysicalDevice>(physicalDevice);

        mFreyaOptions->sampleCount =
            fraPhysicalDevice->QuerySamplesSupport(mFreyaOptions->sampleCount);

        return fraPhysicalDevice;
    }

} // namespace FREYA_NAMESPACE