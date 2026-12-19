#pragma once

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/WindowOptions.hpp"

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    class CompositePass
    {
      public:
        CompositePass(const skr::Arc<Device>&               device,
                      const skr::Arc<WindowOptions>&         freyaOptions,
                      const skr::Arc<Surface>&              surface,
                      vk::RenderPass                        renderPass,
                      vk::PipelineLayout                    pipelineLayout,
                      vk::Pipeline                          compositePipeline,
                      const std::vector<vk::Framebuffer>&   framebuffers,
                      vk::DescriptorPool                    descriptorPool,
                      const vk::DescriptorSetLayout         descriptorSetLayout,
                      const std::vector<vk::DescriptorSet>& descriptorSets);

        ~CompositePass();

        vk::RenderPass& GetRenderPass() { return mRenderPass; }

        vk::Pipeline& GetPipeline() { return mCompositePipeline; }

        std::size_t GetFramebufferCount() const { return mFramebuffers.size(); }
        vk::Framebuffer& GetFramebuffer(std::size_t index)
        {
            return mFramebuffers[index];
        }

        void Begin(const skr::Arc<SwapChain>    swapChain,
                   const skr::Arc<CommandPool>& commandPool,
                   const vk::ClearValue&        clearColor,
                   const DebugRegion& region = DebugLabel::Composite) const;

        /**
         * @brief Begin composite into a custom framebuffer (e.g. RenderTarget).
         *
         * @param renderPass Compatible with this pass's pipeline render pass
         * @param framebuffer Destination framebuffer
         * @param extent      Render area extent
         */
        void Begin(vk::RenderPass               renderPass,
                   vk::Framebuffer              framebuffer,
                   vk::Extent2D                 extent,
                   const skr::Arc<CommandPool>& commandPool,
                   const vk::ClearValue&        clearColor,
                   const DebugRegion& region = DebugLabel::Composite) const;

        void BindPipeline(const skr::Arc<CommandPool>& commandPool,
                          std::uint32_t                frameIndex) const;

        /**
         * @param tonemapHdr 1.0 applies ACES+gamma (deferred HDR Scene Color);
         *                   0.0 leaves LDR inputs untouched (forward).
         * @param coverageBackground When set, alpha comes from the scene
         *                   coverage composited over this straight RGBA
         *                   color (model preview); null = opaque output.
         */
        void DrawFullscreenTriangle(const skr::Arc<CommandPool>& commandPool,
                                    float tonemapHdr = 0.0f, float blur = 0.f,
                                    const glm::vec4* coverageBackground =
                                        nullptr,
                                    bool reverseZ = false) const;

        void End(const skr::Arc<CommandPool> commandPool) const;

        void UpdateDescriptorSet(std::uint32_t          frameIndex,
                                 const skr::Arc<Image>& sceneImage,
                                 const skr::Arc<Image>& bloomImage,
                                 vk::Sampler            sampler,
                                 const skr::Arc<Image>& depthImage = {},
                                 vk::Sampler            depthSampler = {});

        /**
         * @brief Binds the auto exposure multiplier (one float) of a frame.
         *
         * The builder binds a 1.0 fallback for every frame, so the composite
         * is valid without auto exposure. The buffer is kept alive here.
         */
        void SetExposureBuffer(std::uint32_t           frameIndex,
                               const skr::Arc<Buffer>& exposure);

      private:
        struct BoundImages
        {
            vk::ImageView scene {};
            vk::ImageView bloom {};
            vk::ImageView depth {};
            vk::Sampler   sampler {};
            vk::Sampler   depthSampler {};
        };

        skr::Arc<Device>       mDevice;
        skr::Arc<WindowOptions> mWindowOptions;
        skr::Arc<Surface>      mSurface;

        vk::RenderPass     mRenderPass;
        vk::PipelineLayout mPipelineLayout;
        vk::Pipeline       mCompositePipeline;

        std::vector<vk::Framebuffer> mFramebuffers;

        vk::DescriptorPool             mDescriptorPool;
        vk::DescriptorSetLayout        mDescriptorSetLayout;
        std::vector<vk::DescriptorSet> mDescriptorSets;
        std::vector<BoundImages>       mBoundImages;
        std::vector<skr::Arc<Buffer>>  mExposureBuffers;
    };
} // namespace FREYA_NAMESPACE
