#pragma once

#include "Freya/EngineOptions.hpp"
#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Builds the ShadowPass and its VirtualShadowMap (page pool,
     * page table, compute and raster pipelines).
     */
    class ShadowPassBuilder
    {
      public:
        ShadowPassBuilder(
            const skr::Arc<Device>&                      device,
            const skr::Arc<PhysicalDevice>&              physicalDevice,
            const skr::Arc<WindowOptions>&                freyaOptions,
            const skr::Arc<skr::ServiceProvider>&        serviceProvider,
            const skr::Arc<BoneMatrixResources>&         boneResources,
            const skr::Arc<MaterialDescriptorResources>& materials) :
            mDevice(device), mPhysicalDevice(physicalDevice),
            mWindowOptions(freyaOptions), mServiceProvider(serviceProvider),
            mBoneResources(boneResources), mMaterials(materials)
        {
        }

        skr::Arc<ShadowPass> Build();

        /// Physical page budget of the virtual shadow map (default:
        /// WindowOptions::vsmPhysicalPages).
        ShadowPassBuilder& SetVsmPhysicalPages(std::uint32_t pages)
        {
            mVsmPhysicalPages = pages;
            return *this;
        }

      private:
        skr::Arc<Device>                      mDevice;
        skr::Arc<PhysicalDevice>              mPhysicalDevice;
        skr::Arc<WindowOptions>                mWindowOptions;
        skr::Arc<skr::ServiceProvider>        mServiceProvider;
        skr::Arc<BoneMatrixResources>         mBoneResources;
        skr::Arc<MaterialDescriptorResources> mMaterials;
        std::uint32_t                         mVsmPhysicalPages = 0;
    };

} // namespace FREYA_NAMESPACE
