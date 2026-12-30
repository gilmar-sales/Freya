#pragma once

#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/BillboardDraw.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/WindowOptions.hpp"

#include <span>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    enum class BillboardTarget : std::uint32_t
    {
        Hdr = 0,
        Ldr = 1,
    };

    /**
     * @brief Instanced camera-facing quads (VFX HDR or world-space UI LDR).
     */
    class BillboardPass
    {
      public:
        struct Pipelines
        {
            vk::Pipeline alphaDepth {};
            vk::Pipeline alphaNoDepth {};
            vk::Pipeline addDepth {};
            vk::Pipeline addNoDepth {};
        };

        struct DepthInputResources
        {
            vk::DescriptorSetLayout setLayout;
            vk::DescriptorPool      pool;
            /// One per frame in flight, each reading that frame's depth.
            std::vector<vk::DescriptorSet> sets;
        };

        BillboardPass(
            const skr::Arc<Device>&                      device,
            const skr::Arc<WindowOptions>&               freyaOptions,
            const skr::Arc<MaterialDescriptorResources>& materials,
            vk::RenderPass hdrRenderPass, vk::RenderPass ldrRenderPass,
            vk::RenderPass                        offscreenLdrRenderPass,
            vk::PipelineLayout                    pipelineLayout,
            vk::DescriptorSetLayout               setLayout,
            vk::DescriptorPool                    descriptorPool,
            const std::vector<vk::DescriptorSet>& instanceSets,
            std::vector<skr::Arc<Buffer>>         instanceBuffers,
            std::vector<skr::Arc<Buffer>>         connectedBuffers,
            Pipelines hdrPipelines, Pipelines ldrPipelines,
            Pipelines offscreenLdrPipelines, Pipelines hdrConnectedPipelines,
            Pipelines                    ldrConnectedPipelines,
            Pipelines                    offscreenLdrConnectedPipelines,
            std::vector<vk::Framebuffer> ldrFramebuffers, vk::Extent2D extent,
            std::uint32_t maxQuads, std::uint32_t maxConnectedQuads,
            DepthInputResources depthInput);

        ~BillboardPass();

        BillboardPass(const BillboardPass&)            = delete;
        BillboardPass& operator=(const BillboardPass&) = delete;

        /// colors, masks and depths are per frame in flight: the HDR pass
        /// draws into the color and the reactive mask of a frame, tested
        /// against that frame's depth.
        void UpdateHdrTargets(std::span<const skr::Arc<Image>> colors,
                              std::span<const skr::Arc<Image>> masks,
                              std::span<const skr::Arc<Image>> depths,
                              vk::Extent2D                     extent);

        /// depths is per frame in flight.
        void UpdateDepthInputs(std::span<const skr::Arc<Image>> depths);

        void UpdateLdrDepth(std::span<const skr::Arc<Image>> depths,
                            const skr::Arc<SwapChain>&       swapChain);

        /**
         * @brief LDR UI into an offscreen color (e.g. ImGui viewport) after
         * tonemap. Color must be ShaderReadOnlyOptimal; final layout stays
         * ShaderReadOnlyOptimal for sampling.
         */
        void UpdateLdrOffscreen(const skr::Arc<Image>&           color,
                                std::span<const skr::Arc<Image>> depths,
                                vk::Extent2D                     extent);

        void Draw(const skr::Arc<CommandPool>& commandPool,
                  const skr::Arc<SwapChain>& swapChain, BillboardTarget target,
                  BillboardLayer layer, const BillboardDraw& source,
                  const Mat4& view, const Mat4& proj,
                  float nitsScale = 1.0f) const;

      private:
        void destroyHdrFramebuffers();
        void destroyLdrFramebuffers();

        [[nodiscard]] vk::Pipeline pickPipeline(
            BillboardTarget target, BillboardBlend blend, bool depthTest) const;

        [[nodiscard]] vk::Pipeline pickConnectedPipeline(
            BillboardTarget target, BillboardBlend blend, bool depthTest) const;

        skr::Arc<Device>                      mDevice;
        skr::Arc<WindowOptions>               mWindowOptions;
        skr::Arc<MaterialDescriptorResources> mMaterials;

        vk::RenderPass                 mHdrRenderPass {};
        vk::RenderPass                 mLdrRenderPass {};
        vk::RenderPass                 mOffscreenLdrRenderPass {};
        vk::PipelineLayout             mPipelineLayout {};
        vk::DescriptorSetLayout        mSetLayout {};
        vk::DescriptorPool             mDescriptorPool {};
        std::vector<vk::DescriptorSet> mInstanceSets;
        std::vector<skr::Arc<Buffer>>  mInstanceBuffers;
        std::vector<skr::Arc<Buffer>>  mConnectedBuffers;

        Pipelines mHdrPipelines {};
        Pipelines mLdrPipelines {};
        Pipelines mOffscreenLdrPipelines {};

        Pipelines mHdrConnectedPipelines {};
        Pipelines mLdrConnectedPipelines {};
        Pipelines mOffscreenLdrConnectedPipelines {};

        std::vector<vk::Framebuffer> mHdrFramebuffers;
        std::vector<vk::ImageView>   mHdrColorViews;

        /// Per swap chain image and frame in flight (image * mLdrFrameCount
        /// + frame); offscreen, per frame only.
        std::vector<vk::Framebuffer> mLdrFramebuffers;
        std::uint32_t                mLdrFrameCount = 0;
        bool                         mLdrOffscreen  = false;

        vk::DescriptorSetLayout        mDepthInputSetLayout {};
        vk::DescriptorPool             mDepthInputPool {};
        std::vector<vk::DescriptorSet> mDepthInputSets;

        vk::Extent2D  mHdrExtent {};
        vk::Extent2D  mLdrExtent {};
        std::uint32_t mMaxQuads          = 0;
        std::uint32_t mMaxConnectedQuads = 0;
    };

} // namespace FREYA_NAMESPACE
