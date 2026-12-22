#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Core/Passes/PickPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Builder for PickPass objects.
     *
     * Creates the R32_UINT color + depth render pass, pick graphics pipeline
     * (projection UBO set 0, bone SSBO set 1 + entity push constant),
     * descriptor set, staging readback buffer, and an initial framebuffer.
     */
    class PickPassBuilder
    {
      public:
        PickPassBuilder(const skr::Arc<Device>&               device,
                        const skr::Arc<PhysicalDevice>&       physicalDevice,
                        const skr::Arc<WindowOptions>&        freyaOptions,
                        const skr::Arc<EngineOptions>&        engineOptions,
                        const skr::Arc<skr::ServiceProvider>& serviceProvider,
                        const skr::Arc<BoneMatrixResources>&  boneResources) :
            mDevice(device), mPhysicalDevice(physicalDevice),
            mWindowOptions(freyaOptions), mEngineOptions(engineOptions),
            mServiceProvider(serviceProvider), mBoneResources(boneResources)
        {
        }

        /**
         * @brief Builds and returns the PickPass object.
         */
        skr::Arc<PickPass> Build(vk::Extent2D extent = { 1, 1 });

      private:
        vk::RenderPass createRenderPass(vk::Format depthFormat) const;

        skr::Arc<Device>               mDevice;
        skr::Arc<PhysicalDevice>       mPhysicalDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
        skr::Arc<BoneMatrixResources>  mBoneResources;
    };

} // namespace FREYA_NAMESPACE
