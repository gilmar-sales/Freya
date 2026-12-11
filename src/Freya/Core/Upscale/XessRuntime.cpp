#include "Freya/Core/Upscale/XessRuntime.hpp"

#if FREYA_HAS_XESS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#endif

namespace FREYA_NAMESPACE::XessRuntime
{
#if FREYA_HAS_XESS
    namespace
    {
        template <typename Fn>
        bool Resolve(HMODULE module, const char* name, Fn& out)
        {
            out = reinterpret_cast<Fn>(GetProcAddress(module, name));
            return out != nullptr;
        }

        XessEntries LoadEntries()
        {
            XessEntries entries {};
            // The SDK's own redistributable; the user places it next to the
            // executable (the same way amd_fidelityfx_vk.dll is used).
            HMODULE module = LoadLibraryW(L"libxess.dll");
            if (!module)
                return {};

            const bool ok =
                Resolve(module, "xessVKGetRequiredInstanceExtensions",
                        entries.instanceExtensions) &&
                Resolve(module, "xessVKGetRequiredDeviceExtensions",
                        entries.deviceExtensions) &&
                Resolve(module, "xessVKGetRequiredDeviceFeatures",
                        entries.deviceFeatures) &&
                Resolve(module, "xessVKCreateContext", entries.createContext) &&
                Resolve(module, "xessVKInit", entries.init) &&
                Resolve(module, "xessVKExecute", entries.execute) &&
                Resolve(module, "xessDestroyContext", entries.destroyContext) &&
                Resolve(module, "xessGetInputResolution",
                        entries.inputResolution) &&
                Resolve(module, "xessForceLegacyScaleFactors",
                        entries.forceLegacyScaleFactors);
            if (!ok)
                return {};
            return entries;
        }
    } // namespace

    const XessEntries* Entries()
    {
        static const XessEntries entries = LoadEntries();
        return entries.instanceExtensions ? &entries : nullptr;
    }

    bool Available()
    {
        return Entries() != nullptr;
    }

    std::vector<const char*> RequiredInstanceExtensions()
    {
        const auto* api = Entries();
        if (!api)
            return {};

        std::uint32_t      count      = 0;
        const char* const* extensions = nullptr;
        std::uint32_t      apiVersion = 0;
        if (api->instanceExtensions(&count, &extensions, &apiVersion) !=
                XESS_RESULT_SUCCESS ||
            !extensions)
            return {};
        return { extensions, extensions + count };
    }

    std::vector<const char*> RequiredDeviceExtensions(
        const VkInstance instance, const VkPhysicalDevice physicalDevice)
    {
        const auto* api = Entries();
        if (!api)
            return {};

        std::uint32_t      count      = 0;
        const char* const* extensions = nullptr;
        if (api->deviceExtensions(instance, physicalDevice, &count,
                                  &extensions) != XESS_RESULT_SUCCESS ||
            !extensions)
            return {};
        return { extensions, extensions + count };
    }

    void PatchDeviceFeatures(const VkInstance           instance,
                             const VkPhysicalDevice     physicalDevice,
                             VkPhysicalDeviceFeatures2* features)
    {
        const auto* api = Entries();
        if (!api || !features)
            return;

        void* head = features;
        api->deviceFeatures(instance, physicalDevice, &head);
    }
#else
    bool Available()
    {
        return false;
    }

    std::vector<const char*> RequiredInstanceExtensions()
    {
        return {};
    }

    std::vector<const char*> RequiredDeviceExtensions(VkInstance,
                                                      VkPhysicalDevice)
    {
        return {};
    }

    void PatchDeviceFeatures(VkInstance, VkPhysicalDevice,
                             VkPhysicalDeviceFeatures2*)
    {
    }
#endif
} // namespace FREYA_NAMESPACE::XessRuntime
