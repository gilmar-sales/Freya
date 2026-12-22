#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MaterialTechniqueRegistry.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Core/Passes/DeferredCompressedPass.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    class SwapChain;

    /**
     * @brief Builder for DeferredCompressedPass objects.
     */
    class DeferredCompressedPassBuilder
    {
      public:
        DeferredCompressedPassBuilder(
            const skr::Arc<Device>&                      device,
            const skr::Arc<PhysicalDevice>&              physicalDevice,
            const skr::Arc<Surface>&                     surface,
            const skr::Arc<WindowOptions>&               freyaOptions,
            const skr::Arc<EngineOptions>&               engineOptions,
            const skr::Arc<skr::ServiceProvider>&        serviceProvider,
            const skr::Arc<LightService>&                lightService,
            const skr::Arc<IBLService>&                  iblService,
            const skr::Arc<ShadowPass>&                  shadowPass,
            const skr::Arc<MaterialDescriptorResources>& materialResources,
            const skr::Arc<BoneMatrixResources>&         boneResources) :
            mDevice(device), mPhysicalDevice(physicalDevice), mSurface(surface),
            mWindowOptions(freyaOptions), mEngineOptions(engineOptions),
            mServiceProvider(serviceProvider), mLightService(lightService),
            mIblService(iblService), mShadowPass(shadowPass),
            mMaterialResources(materialResources), mBoneResources(boneResources)
        {
        }

        skr::Arc<DeferredCompressedPass> Build(
            const skr::Arc<SwapChain>& swapChain, vk::Extent2D extent = {});

        vk::RenderPass     createGeometryRenderPass() const;
        vk::RenderPass     createLightingRenderPass() const;
        LightCullResources createLightCull(
            vk::Extent2D                          extent,
            const std::vector<GBufferSlotImages>& slotImages,
            const skr::Arc<Buffer>&               uniformBuffer,
            vk::Sampler                           depthSampler) const;

      private:
        skr::Arc<Device>                      mDevice;
        skr::Arc<PhysicalDevice>              mPhysicalDevice;
        skr::Arc<Surface>                     mSurface;
        skr::Arc<WindowOptions>               mWindowOptions;
        skr::Arc<EngineOptions>               mEngineOptions;
        skr::Arc<skr::ServiceProvider>        mServiceProvider;
        skr::Arc<LightService>                mLightService;
        skr::Arc<IBLService>                  mIblService;
        skr::Arc<ShadowPass>                  mShadowPass;
        skr::Arc<MaterialDescriptorResources> mMaterialResources;
        skr::Arc<BoneMatrixResources>         mBoneResources;
    };
} // namespace FREYA_NAMESPACE
