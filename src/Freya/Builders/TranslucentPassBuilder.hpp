#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Core/Passes/TranslucentPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

#include <span>

namespace FREYA_NAMESPACE
{
    class TranslucentPassBuilder
    {
      public:
        TranslucentPassBuilder(
            const skr::Arc<Device>&                      device,
            const skr::Arc<PhysicalDevice>&              physicalDevice,
            const skr::Arc<Surface>&                     surface,
            const skr::Arc<WindowOptions>&               freyaOptions,
            const skr::Arc<EngineOptions>&               engineOptions,
            const skr::Arc<MaterialDescriptorResources>& materialResources,
            const skr::Arc<BoneMatrixResources>&         boneResources,
            const skr::Arc<LightService>&                lightService,
            const skr::Arc<IBLService>&                  iblService,
            const skr::Arc<skr::ServiceProvider>&        serviceProvider);

        /**
         * @brief Build OIT pass.
         * @param depthImages The deferred depth of each frame in flight, so a
         *        frame is tested against the depth it has just written.
         */
        skr::Arc<TranslucentPass> Build(
            const skr::Arc<SwapChain>&       swapChain,
            std::span<const skr::Arc<Image>> depthImages,
            vk::Extent2D                     extent = {});

      private:
        skr::Arc<Device>                      mDevice;
        skr::Arc<PhysicalDevice>              mPhysicalDevice;
        skr::Arc<Surface>                     mSurface;
        skr::Arc<WindowOptions>               mWindowOptions;
        skr::Arc<EngineOptions>               mEngineOptions;
        skr::Arc<MaterialDescriptorResources> mMaterialResources;
        skr::Arc<BoneMatrixResources>         mBoneResources;
        skr::Arc<LightService>                mLightService;
        skr::Arc<IBLService>                  mIblService;
        skr::Arc<skr::ServiceProvider>        mServiceProvider;
    };

} // namespace FREYA_NAMESPACE
