#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/FreyaOptions.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Builder for ShadowPass objects.
     *
     * Creates the depth-only shadow render passes (spot + point
     * multiview), depth pipelines (bone SSBO set 0, bindless materials set
     * 1, shadow UBO set 2), spot/point depth image arrays, per-slot
     * multiview point framebuffers,
     * per-layer spot framebuffers, the ring-buffered host-visible
     * ShadowUniformBuffer with descriptor sets, and the hardware comparison
     * sampler used for shadow sampling, plus the sun's VirtualShadowMap.
     */
    class ShadowPassBuilder
    {
      public:
        ShadowPassBuilder(
            const skr::Arc<Device>&                      device,
            const skr::Arc<PhysicalDevice>&              physicalDevice,
            const skr::Arc<FreyaOptions>&                freyaOptions,
            const skr::Arc<skr::ServiceProvider>&        serviceProvider,
            const skr::Arc<BoneMatrixResources>&         boneResources,
            const skr::Arc<MaterialDescriptorResources>& materials) :
            mDevice(device), mPhysicalDevice(physicalDevice),
            mFreyaOptions(freyaOptions), mServiceProvider(serviceProvider),
            mBoneResources(boneResources), mMaterials(materials)
        {
        }

        /**
         * @brief Builds and returns the ShadowPass object.
         * @return Shared pointer to created ShadowPass
         */
        skr::Arc<ShadowPass> Build();

        /// Physical page budget of the sun's virtual shadow map (default:
        /// FreyaOptions::vsmPhysicalPages).
        ShadowPassBuilder& SetVsmPhysicalPages(std::uint32_t pages)
        {
            mVsmPhysicalPages = pages;
            return *this;
        }

      private:
        /**
         * @brief Result of creating a depth image array (or cube array).
         */
        struct ArrayImage
        {
            vk::Image                  image;
            MemoryAllocation           memory {};
            vk::ImageView              arrayView;
            std::vector<vk::ImageView> layerViews;
        };

        vk::RenderPass createRenderPass(vk::Format depthFormat) const;

        vk::RenderPass createMultiviewRenderPass(vk::Format    depthFormat,
                                                 std::uint32_t viewCount) const;

        ArrayImage createArrayImage(vk::Format        format,
                                    std::uint32_t     resolution,
                                    std::uint32_t     layerCount,
                                    bool              cubeCompatible,
                                    vk::ImageViewType arrayViewType) const;

        std::vector<vk::Framebuffer> createFramebuffers(
            vk::RenderPass                    renderPass,
            const std::vector<vk::ImageView>& layerViews,
            std::uint32_t                     resolution) const;

        void transitionToReadOnly(vk::Image     image,
                                  std::uint32_t layerCount,
                                  vk::Format    format) const;

        skr::Arc<Device>                      mDevice;
        skr::Arc<PhysicalDevice>              mPhysicalDevice;
        skr::Arc<FreyaOptions>                mFreyaOptions;
        skr::Arc<skr::ServiceProvider>        mServiceProvider;
        skr::Arc<BoneMatrixResources>         mBoneResources;
        skr::Arc<MaterialDescriptorResources> mMaterials;
        std::uint32_t                         mVsmPhysicalPages = 0;
    };

} // namespace FREYA_NAMESPACE
