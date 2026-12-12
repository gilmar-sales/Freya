#include "Freya/Core/Vulkan/PhysicalDevice.hpp"

namespace FREYA_NAMESPACE
{

    SwapChainSupportDetails PhysicalDevice::QuerySwapChainSupport(
        const vk::SurfaceKHR surface) const
    {
        auto details = SwapChainSupportDetails {
            .capabilities = mPhysicalDevice.getSurfaceCapabilitiesKHR(surface),
            .formats      = mPhysicalDevice.getSurfaceFormatsKHR(surface),
            .presentModes = mPhysicalDevice.getSurfacePresentModesKHR(surface)
        };

        return details;
    }

    bool PhysicalDevice::TryQueryCompatibleMemoryType(
        const std::uint32_t           typeFilter,
        const vk::MemoryPropertyFlags properties,
        std::uint32_t&                outIndex) const
    {
        const auto memoryProperties = mPhysicalDevice.getMemoryProperties();

        for (uint32_t i = 0; i < memoryProperties.memoryTypeCount; i++)
        {
            if ((typeFilter & (1 << i)) &&
                (memoryProperties.memoryTypes[i].propertyFlags & properties) ==
                    properties)
            {
                outIndex = i;
                return true;
            }
        }

        return false;
    }

    std::uint32_t PhysicalDevice::QueryCompatibleMemoryType(
        const std::uint32_t           typeFilter,
        const vk::MemoryPropertyFlags properties) const
    {
        std::uint32_t index = 0;
        if (TryQueryCompatibleMemoryType(typeFilter, properties, index))
            return index;

        assert(!"Failed to find suitable memory type.");

        return 0;
    }

    vk::Format PhysicalDevice::GetDepthFormat(DepthPrecision precision) const
    {
        const auto lowCandidates = std::vector {
            vk::Format::eD16Unorm,        vk::Format::eD16UnormS8Uint,
            vk::Format::eD24UnormS8Uint,  vk::Format::eD32Sfloat,
            vk::Format::eD32SfloatS8Uint,
        };
        // Freya does not use stencil, so the default prefers D32_SFLOAT.
        // D24_UNORM_S8_UINT stays as a fallback for devices without D32.
        const auto standardCandidates = std::vector {
            vk::Format::eD32Sfloat,       vk::Format::eD24UnormS8Uint,
            vk::Format::eD16UnormS8Uint,  vk::Format::eD16Unorm,
            vk::Format::eD32SfloatS8Uint,
        };
        const auto highCandidates = std::vector {
            vk::Format::eD32Sfloat,      vk::Format::eD32SfloatS8Uint,
            vk::Format::eD24UnormS8Uint, vk::Format::eD16UnormS8Uint,
            vk::Format::eD16Unorm,
        };

        const auto& candidates =
            precision == DepthPrecision::High  ? highCandidates
            : precision == DepthPrecision::Low ? lowCandidates
                                               : standardCandidates;

        constexpr auto depthFeature =
            vk::FormatFeatureFlagBits::eDepthStencilAttachment;
        for (auto& format : candidates)
        {

            if (auto props = mPhysicalDevice.getFormatProperties(format);
                (props.optimalTilingFeatures & depthFeature) == depthFeature)
            {
                return format;
            }
        }

        return candidates.front();
    }

    vk::ImageAspectFlags DepthAspectMask(vk::Format format)
    {
        switch (format)
        {
            case vk::Format::eD16UnormS8Uint:
            case vk::Format::eD24UnormS8Uint:
            case vk::Format::eD32SfloatS8Uint:
                return vk::ImageAspectFlagBits::eDepth |
                       vk::ImageAspectFlagBits::eStencil;
            default:
                return vk::ImageAspectFlagBits::eDepth;
        }
    }
    std::vector<const char*> PhysicalDevice::FilterSupportedExtensions(
        std::vector<const char*> requestedExtensions) const
    {
        auto supportedExtensions =
            mPhysicalDevice.enumerateDeviceExtensionProperties();
        auto filteredExtensions = std::vector<const char*>();
        filteredExtensions.reserve(requestedExtensions.size());

        std::ranges::copy_if(
            requestedExtensions,
            std::back_inserter(filteredExtensions),
            [&](const char* extension) {
                return std::ranges::find_if(
                           supportedExtensions,
                           [extension](
                               vk::ExtensionProperties& extensionProperties) {
                               return std::strcmp(
                                          extensionProperties.extensionName,
                                          extension) == 0;
                           }) != supportedExtensions.end();
            });

        return std::move(filteredExtensions);
    }
} // namespace FREYA_NAMESPACE
