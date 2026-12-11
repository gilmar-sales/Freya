#include "Freya/Builders/DeviceBuilder.hpp"

#include "Freya/Core/Upscale/XessRuntime.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"

#include <algorithm>
#include <cstring>

namespace FREYA_NAMESPACE
{
    std::vector<const char*> DeviceBuilder::OptionalExtensions = {
        "VK_EXT_memory_priority", "VK_EXT_pageable_device_local_memory",
        "VK_EXT_memory_budget"
    };

    skr::Arc<Device> DeviceBuilder::Build()
    {
        mLogger->Assert(mInstance != nullptr,
                        "Could not create an 'fra::Device' "
                        "with an invalid 'fra::Instance'");

        mLogger->Assert(mPhysicalDevice != nullptr,
                        "Could not create an 'fra::Device' with "
                        "an invalid 'fra::PhysicalDevice'");

        auto indices = findQueueFamilies(mPhysicalDevice->Get());

        std::vector<vk::DeviceQueueCreateInfo> queueCreateInfos;

        std::set uniqueQueueFamilies = {
            indices.graphicsFamily.value(),
            indices.presentFamily.value(),
            indices.transferFamily.value(),
        };

        float queuePriority = 1.0f;
        for (uint32_t queueFamily : uniqueQueueFamilies)
        {
            auto queueCreateInfo =
                vk::DeviceQueueCreateInfo()
                    .setQueueFamilyIndex(queueFamily)
                    .setQueueCount(1)
                    .setPQueuePriorities(&queuePriority);

            queueCreateInfos.push_back(queueCreateInfo);
        }

        auto vulkan13Features = vk::PhysicalDeviceVulkan13Features {};
        auto vulkan12Features = vk::PhysicalDeviceVulkan12Features {};
        auto vulkan11Features = vk::PhysicalDeviceVulkan11Features {};
        auto features2 =
            vk::PhysicalDeviceFeatures2 {}.setPNext(&vulkan11Features);
        vulkan11Features.setPNext(&vulkan12Features);
        vulkan12Features.setPNext(&vulkan13Features);
        mPhysicalDevice->Get().getFeatures2(&features2);

        mLogger->Assert(features2.features.imageCubeArray,
                        "Physical device does not support imageCubeArray "
                        "(required for point shadow maps)");
        mLogger->Assert(features2.features.multiDrawIndirect,
                        "Physical device does not support multiDrawIndirect "
                        "(required for GPU-driven draws)");
        mLogger->Assert(
            features2.features.drawIndirectFirstInstance,
            "Physical device does not support drawIndirectFirstInstance "
            "(required for GPU-driven draws)");
        mLogger->Assert(vulkan12Features.drawIndirectCount,
                        "Physical device does not support drawIndirectCount "
                        "(required for GPU-driven draws)");
        mLogger->Assert(vulkan12Features.scalarBlockLayout,
                        "Physical device does not support scalarBlockLayout "
                        "(required for packed scene TRS upload)");
        mLogger->Assert(vulkan12Features.descriptorIndexing,
                        "Physical device does not support descriptorIndexing "
                        "(required for bindless materials)");
        mLogger->Assert(
            vulkan12Features.runtimeDescriptorArray,
            "Physical device does not support runtimeDescriptorArray "
            "(required for bindless materials)");
        mLogger->Assert(
            vulkan12Features.shaderSampledImageArrayNonUniformIndexing,
            "Physical device does not support "
            "shaderSampledImageArrayNonUniformIndexing "
            "(required for bindless materials)");
        mLogger->Assert(vulkan12Features.descriptorBindingPartiallyBound,
                        "Physical device does not support "
                        "descriptorBindingPartiallyBound "
                        "(required for bindless materials)");
        mLogger->Assert(
            vulkan12Features.descriptorBindingSampledImageUpdateAfterBind,
            "Physical device does not support "
            "descriptorBindingSampledImageUpdateAfterBind "
            "(required for bindless materials)");
        mLogger->Assert(vulkan11Features.multiview,
                        "Physical device does not support multiview "
                        "(required for CSM shadow maps)");
        mLogger->Assert(features2.features.fragmentStoresAndAtomics &&
                            features2.features.shaderClipDistance &&
                            vulkan11Features.shaderDrawParameters,
                        "Physical device does not support "
                        "fragmentStoresAndAtomics / shaderClipDistance / "
                        "shaderDrawParameters (required for virtual shadow "
                        "maps)");
        mLogger->Assert(vulkan13Features.shaderDemoteToHelperInvocation,
                        "Physical device does not support "
                        "shaderDemoteToHelperInvocation "
                        "(required for discard in fragment shaders)");

        auto multiviewProps = vk::PhysicalDeviceMultiviewProperties {};
        auto props2         = vk::PhysicalDeviceProperties2 {};
        props2.pNext        = &multiviewProps;
        mPhysicalDevice->Get().getProperties2(&props2);
        mLogger->Assert(multiviewProps.maxMultiviewViewCount >= 4,
                        "Physical device maxMultiviewViewCount < 4 "
                        "(required for CSM shadow maps)");

        auto enabled13 = vk::PhysicalDeviceVulkan13Features {}
                             .setShaderDemoteToHelperInvocation(true);

        auto enabled12 =
            vk::PhysicalDeviceVulkan12Features {}
                .setDrawIndirectCount(true)
                .setTimelineSemaphore(true)
                .setScalarBlockLayout(true)
                .setDescriptorIndexing(true)
                .setRuntimeDescriptorArray(true)
                .setShaderSampledImageArrayNonUniformIndexing(true)
                .setDescriptorBindingPartiallyBound(true)
                .setDescriptorBindingSampledImageUpdateAfterBind(true)
                .setDescriptorBindingStorageBufferUpdateAfterBind(true)
                // FSR 3.1 (amd_fidelityfx_vk.dll) SPIR-V declares Float16.
                // Enabled only when the GPU has it.
                .setShaderFloat16(vulkan12Features.shaderFloat16);
        enabled12.setPNext(&enabled13);

        auto enabled11 = vk::PhysicalDeviceVulkan11Features {}
                             .setMultiview(true)
                             .setShaderDrawParameters(true);
        enabled11.setPNext(&enabled12);

        auto enabledFeatures =
            vk::PhysicalDeviceFeatures()
                .setDepthClamp(features2.features.depthClamp)
                .setDepthBounds(false)
                .setSamplerAnisotropy(features2.features.samplerAnisotropy)
                .setImageCubeArray(true)
                .setMultiDrawIndirect(true)
                .setDrawIndirectFirstInstance(true)
                .setIndependentBlend(true)
                .setFragmentStoresAndAtomics(true)
                .setShaderClipDistance(true)
                // FSR 3.1 SPIR-V declares Int16. Enabled only when the GPU
                // has it.
                .setShaderInt16(features2.features.shaderInt16)
                // Enabled only when the GPU has it; TexturePool checks
                // SupportsSampledFormat before using BC formats.
                .setTextureCompressionBC(
                    features2.features.textureCompressionBC);

        auto features2Enable = vk::PhysicalDeviceFeatures2 {}
                                   .setFeatures(enabledFeatures)
                                   .setPNext(&enabled11);

        auto optionalExtensions =
            mPhysicalDevice->FilterSupportedExtensions(OptionalExtensions);

        mDeviceExtensions.insert(mDeviceExtensions.end(),
                                 optionalExtensions.begin(),
                                 optionalExtensions.end());

        // XeSS prerequisites are part of device creation, so they are requested
        // whenever libxess.dll is present, not only when XeSS is the startup
        // choice: the upscaler can be switched to XeSS at run time.
        if (mUpscaler == UpscalerKind::Xess || XessRuntime::Available())
        {
            const auto vkInstance = static_cast<VkInstance>(mInstance->Get());
            const auto vkPhysical =
                static_cast<VkPhysicalDevice>(mPhysicalDevice->Get());

            // Only the extensions this adapter offers; a duplicate name would
            // be rejected by vkCreateDevice.
            auto xessExtensions = mPhysicalDevice->FilterSupportedExtensions(
                XessRuntime::RequiredDeviceExtensions(vkInstance, vkPhysical));
            for (const auto* extension : xessExtensions)
            {
                const bool present = std::ranges::any_of(
                    mDeviceExtensions, [extension](const char* enabled) {
                        return std::strcmp(enabled, extension) == 0;
                    });
                if (!present)
                    mDeviceExtensions.push_back(extension);
            }

            XessRuntime::PatchDeviceFeatures(
                vkInstance, vkPhysical,
                reinterpret_cast<VkPhysicalDeviceFeatures2*>(&features2Enable));
        }

        auto createInfo =
            vk::DeviceCreateInfo()
                .setPNext(&features2Enable)
                .setQueueCreateInfoCount(queueCreateInfos.size())
                .setPQueueCreateInfos(queueCreateInfos.data())
                .setEnabledExtensionCount(mDeviceExtensions.size())
                .setPpEnabledExtensionNames(mDeviceExtensions.data());

        mLogger->LogTrace("Creating logical device.");

        mLogger->LogTrace("\tEnabled Extensions: {}", mDeviceExtensions.size());
        for (const auto& extension : mDeviceExtensions)
        {
            mLogger->LogTrace("\t\t{}", extension);
        }

        vk::Device device = mPhysicalDevice->Get().createDevice(createInfo);

        mLogger->Assert(device, "Could not create logical device.");

        auto graphicsQueue = device.getQueue(indices.graphicsFamily.value(), 0);
        auto presentQueue  = device.getQueue(indices.presentFamily.value(), 0);
        auto transferQueue = device.getQueue(indices.transferFamily.value(), 0);

        mLogger->LogTrace("Building 'fra::Device'.");

        mLogger->LogTrace("\tGraphicsQueue: {}",
                          indices.graphicsFamily.value());
        mLogger->LogTrace("\tPresentQueue: {}", indices.presentFamily.value());
        mLogger->LogTrace("\tTransferQueue: {}",
                          indices.transferFamily.value());

        const bool memoryPriorityEnabled =
            std::ranges::find(optionalExtensions,
                              std::string_view("VK_EXT_memory_priority")) !=
            optionalExtensions.end();

        const bool memoryBudgetEnabled =
            std::ranges::find(optionalExtensions,
                              std::string_view("VK_EXT_memory_budget")) !=
            optionalExtensions.end();

        auto allocator = skr::MakeArc<MemoryAllocator>(
            static_cast<VkInstance>(mInstance->Get()),
            static_cast<VkPhysicalDevice>(mPhysicalDevice->Get()),
            static_cast<VkDevice>(device), VK_API_VERSION_1_3,
            memoryPriorityEnabled, memoryBudgetEnabled);

        auto built = skr::MakeArc<Device>(
            mPhysicalDevice,
            device,
            graphicsQueue,
            presentQueue,
            transferQueue,
            indices,
            std::move(allocator));
        switch (built->LoadPipelineCache(mPipelineCacheData))
        {
            case Device::PipelineCacheLoad::Seeded:
                mLogger->LogTrace("Pipeline cache seeded ({} bytes)",
                                  mPipelineCacheData.size());
                break;
            case Device::PipelineCacheLoad::Discarded:
                mLogger->LogWarning("Pipeline cache discarded: it was built "
                                    "for another GPU or driver");
                break;
            case Device::PipelineCacheLoad::Empty:
                break;
        }
        return built;
    }

    QueueFamilyIndices DeviceBuilder::findQueueFamilies(
        const vk::PhysicalDevice device) const
    {
        QueueFamilyIndices indices;

        auto queueFamilies = device.getQueueFamilyProperties();

        int i = 0;
        for (const auto& queueFamily : queueFamilies)
        {
            if (queueFamily.queueFlags & vk::QueueFlagBits::eGraphics)
            {
                indices.graphicsFamily = i;
            }

            if (queueFamily.queueFlags & vk::QueueFlagBits::eTransfer)
            {
                indices.transferFamily = i;
            }

            mLogger->Assert(
                mSurface != nullptr,
                "Could not create fra::Device with an invalid surface.");

            VkBool32 presentSupport =
                device.getSurfaceSupportKHR(i, mSurface->Get());

            if (presentSupport)
            {
                indices.presentFamily = i;
            }

            if (indices.isComplete())
            {
                break;
            }

            i++;
        }

        return indices;
    }
} // namespace FREYA_NAMESPACE
