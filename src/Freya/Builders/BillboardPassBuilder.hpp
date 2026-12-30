#pragma once

#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/Billboard/BillboardPass.hpp"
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
    class BillboardPassBuilder
    {
      public:
        BillboardPassBuilder(
            const skr::Arc<Device>&                      device,
            const skr::Arc<PhysicalDevice>&              physicalDevice,
            const skr::Arc<Surface>&                     surface,
            const skr::Arc<WindowOptions>&               freyaOptions,
            const skr::Arc<EngineOptions>&               engineOptions,
            const skr::Arc<MaterialDescriptorResources>& materials,
            const skr::Arc<skr::ServiceProvider>&        serviceProvider);

        /**
         * @param depthImages The scene depth of each frame in flight.
         * @param renderExtent Scene resolution. When it differs from the
         *        swap chain (upscaling), no LDR pass is built: the LDR pass
         *        needs a swap-chain-sized framebuffer with the scene depth.
         */
        skr::Arc<BillboardPass> Build(
            const skr::Arc<SwapChain>&       swapChain,
            std::span<const skr::Arc<Image>> depthImages,
            vk::Extent2D                     renderExtent = {});

      private:
        [[nodiscard]] vk::RenderPass createHdrRenderPass(
            vk::Format depthFormat) const;
        [[nodiscard]] vk::RenderPass createLdrRenderPass(
            vk::Format depthFormat) const;
        [[nodiscard]] vk::RenderPass createOffscreenLdrRenderPass(
            vk::Format depthFormat) const;
        [[nodiscard]] vk::Pipeline createPipeline(
            vk::ShaderModule vert, vk::ShaderModule frag,
            vk::PipelineLayout layout, vk::RenderPass renderPass, bool additive,
            bool depthTest, bool withMask = false) const;

        skr::Arc<Device>                      mDevice;
        skr::Arc<PhysicalDevice>              mPhysicalDevice;
        skr::Arc<Surface>                     mSurface;
        skr::Arc<WindowOptions>               mWindowOptions;
        skr::Arc<EngineOptions>               mEngineOptions;
        skr::Arc<MaterialDescriptorResources> mMaterials;
        skr::Arc<skr::ServiceProvider>        mServiceProvider;
    };

} // namespace FREYA_NAMESPACE
