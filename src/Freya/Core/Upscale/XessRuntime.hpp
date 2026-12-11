#pragma once

#include "Freya/Config.hpp"

#include <vulkan/vulkan.h>

#include <vector>

#if FREYA_HAS_XESS
    #include <xess/xess_vk.h>
#endif

namespace FREYA_NAMESPACE
{
    /**
     * @brief Intel XeSS runtime queries (libxess.dll, loaded at runtime).
     *
     * XeSS needs extra instance extensions, device extensions and device
     * features, so they must be requested before the instance and the device
     * are created. Every function here is a no-op returning empty results
     * when Freya was built without FREYA_XESS_SDK_DIR or when libxess.dll is
     * not next to the executable.
     */
    namespace XessRuntime
    {
        /// True when the SDK was compiled in and libxess.dll loads.
        [[nodiscard]] bool Available();

        /// Instance extensions XeSS needs (before vkCreateInstance).
        [[nodiscard]] std::vector<const char*> RequiredInstanceExtensions();

        /// Device extensions XeSS needs for the given physical device.
        [[nodiscard]] std::vector<const char*> RequiredDeviceExtensions(
            VkInstance instance, VkPhysicalDevice physicalDevice);

        /**
         * @brief Adds the features XeSS needs to a VkPhysicalDeviceFeatures2
         * chain. The library appends its structures to the chain of the
         * given struct, so it must be the head of the device's pNext chain.
         */
        void PatchDeviceFeatures(VkInstance                 instance,
                                 VkPhysicalDevice           physicalDevice,
                                 VkPhysicalDeviceFeatures2* features);

#if FREYA_HAS_XESS
        /// Entry points of libxess.dll, resolved once. Null when unavailable.
        struct XessEntries
        {
            decltype(&xessVKGetRequiredInstanceExtensions) instanceExtensions;
            decltype(&xessVKGetRequiredDeviceExtensions)   deviceExtensions;
            decltype(&xessVKGetRequiredDeviceFeatures)     deviceFeatures;
            decltype(&xessVKCreateContext)                 createContext;
            decltype(&xessVKInit)                          init;
            decltype(&xessVKExecute)                       execute;
            decltype(&xessDestroyContext)                  destroyContext;
            decltype(&xessGetInputResolution)              inputResolution;
            decltype(&xessForceLegacyScaleFactors) forceLegacyScaleFactors;
        };

        /// Null when libxess.dll is not available.
        [[nodiscard]] const XessEntries* Entries();
#endif
    } // namespace XessRuntime

} // namespace FREYA_NAMESPACE
