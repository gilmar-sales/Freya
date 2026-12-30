#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/Gpu/ImpostorGpu.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"
#include "Freya/Math/Math.hpp"
#include "Freya/WindowOptions.hpp"

#include <functional>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * Balanced G-buffer (160-bit color with velocity) + HDR Scene Color.
     *
     * Attachments: depth, albedo+matID, normal+flags, PBR, sceneColor HDR,
     * velocity RG16F.
     * Subpasses: depth pre-pass → G-buffer (emissive into scene color).
     * SSAO runs after geometry End(). Lighting is a separate render pass
     * (BeginLighting / EndLighting) with additive fullscreen shading.
     * Translucency / bloom / composite run after lighting.
     */
    enum : std::uint32_t
    {
        DefDepthAttachment,
        DefAlbedoAttachment,
        DefNormalAttachment,
        DefPbrAttachment,
        DefSceneColorAttachment,
        DefVelocityAttachment,
    };

    enum : std::uint32_t
    {
        DefDepthPrePass,
        DefGBufferPass,
        DefLightingPass,
    };

    /**
     * @brief One full G-buffer image set for a single flight slot.
     *
     * Every frame in flight renders into its own slot so concurrently
     * executing command buffers never share attachments.
     */
    struct GBufferSlotImages
    {
        skr::Arc<Image> albedo;
        skr::Arc<Image> normal;
        skr::Arc<Image> pbr;
        skr::Arc<Image> sceneColor;
        skr::Arc<Image> velocity;
        skr::Arc<Image> depth;
    };

    /// Creates a full-resolution image with the sceneColor format/usage.
    using EmissiveImageFactory = std::function<skr::Arc<Image>()>;

    /**
     * @brief Tiled light culling (light_cull.comp) owned by the deferred
     * pass: one 16x16-pixel tile list of point/spot lights per screen tile,
     * rebuilt from the frame's depth right before lighting.
     */
    struct LightCullResources
    {
        vk::Pipeline                   pipeline;
        vk::PipelineLayout             pipelineLayout;
        vk::DescriptorSetLayout        setLayout;
        vk::DescriptorPool             descriptorPool;
        std::vector<vk::DescriptorSet> sets; ///< one per flight slot
        skr::Arc<Buffer>               tiles;
        std::uint32_t                  tileCountX = 0;
        std::uint32_t                  tileCountY = 0;
    };

    class DeferredCompressedPass
    {
      public:
        DeferredCompressedPass(
            const skr::Arc<Device>&        device,
            const skr::Arc<WindowOptions>& freyaOptions,
            const skr::Arc<Surface>& surface, const vk::RenderPass renderPass,
            const vk::PipelineLayout  vertexPipelineLayout,
            const vk::PipelineLayout  fullscreenPipelineLayout,
            const vk::Pipeline        depthPrepassPipeline,
            std::vector<vk::Pipeline> gbufferTechniques,
            const vk::Pipeline        lightingPipeline,
            const skr::Arc<Buffer>&   uniformBuffer,
            const std::vector<vk::DescriptorSetLayout>&  descriptorSetLayouts,
            const std::vector<vk::DescriptorSet>&        descriptorSets,
            const vk::DescriptorPool                     descriptorPool,
            const std::vector<GBufferSlotImages>&        slotImages,
            const std::vector<vk::Framebuffer>&          framebuffers,
            const vk::RenderPass                         lightingRenderPass,
            const std::vector<vk::Framebuffer>&          lightingFramebuffers,
            const vk::DescriptorSetLayout                lightingSetLayout,
            const vk::DescriptorPool                     lightingDescriptorPool,
            const std::vector<vk::DescriptorSet>&        lightingSets,
            const skr::Arc<MaterialDescriptorResources>& materialResources,
            const skr::Arc<BoneMatrixResources>&         boneResources,
            const vk::Sampler gbufferSampler, vk::Extent2D extent,
            LightCullResources lightCull, EmissiveImageFactory emissiveFactory);

        ~DeferredCompressedPass();

        vk::RenderPass& GetRenderPass() { return mRenderPass; }

        vk::PipelineLayout& GetVertexPipelineLayout()
        {
            return mVertexPipelineLayout;
        }

        vk::PipelineLayout& GetFullscreenPipelineLayout()
        {
            return mFullscreenPipelineLayout;
        }

        vk::Pipeline& GetPipeline(std::uint32_t subpass);

        /// Takes ownership of the objects DrawImpostors uses.
        void SetImpostorPipeline(vk::Pipeline            pipeline,
                                 vk::PipelineLayout      layout,
                                 vk::DescriptorSetLayout setLayout)
        {
            mImpostorPipeline  = pipeline;
            mImpostorLayout    = layout;
            mImpostorSetLayout = setLayout;
        }

        /// Draws the frame's impostors. Call inside the G-buffer subpass,
        /// after the meshes.
        void DrawImpostors(const skr::Arc<CommandPool>& commandPool,
                           std::uint32_t frameIndex, const ImpostorDraw& draw);

        /// HDR scene color (emissive + lighting). Used as composite “opaque”.
        skr::Arc<Image> GetOpaqueImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).sceneColor;
        }
        skr::Arc<Image> GetSceneColorImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).sceneColor;
        }
        skr::Arc<Image> GetDepthImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).depth;
        }
        skr::Arc<Image> GetVelocityImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).velocity;
        }
        skr::Arc<Image> GetAlbedoImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).albedo;
        }
        skr::Arc<Image> GetNormalImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).normal;
        }
        skr::Arc<Image> GetPbrImage(std::uint32_t frameIndex) const
        {
            return Slot(frameIndex).pbr;
        }

        void Begin(const skr::Arc<SwapChain>    swapChain,
                   const skr::Arc<CommandPool>& commandPool) const;

        void NextSubpass(const skr::Arc<CommandPool>& commandPool) const;

        void BindPipeline(std::uint32_t                subpass,
                          const skr::Arc<CommandPool>& commandPool,
                          std::uint32_t                frameIndex) const;

        void BindGBufferTechnique(std::uint32_t                techniqueId,
                                  const skr::Arc<CommandPool>& commandPool,
                                  std::uint32_t frameIndex) const;

        void AdvanceSubpass(std::uint32_t                subpass,
                            const skr::Arc<CommandPool>& commandPool,
                            std::uint32_t                frameIndex) const;

        void DrawLighting(const skr::Arc<CommandPool>& commandPool,
                          std::uint32_t                frameIndex,
                          std::uint32_t                lightingDebug = 0) const;

        void BeginLighting(const skr::Arc<CommandPool>& commandPool,
                           const skr::Arc<Image>&       ssaoImage,
                           const skr::Arc<Image>&       shadowMaskImage,
                           std::uint32_t frameIndex, float exposure) const;

        void EndLighting(const skr::Arc<CommandPool>& commandPool) const;

        /**
         * @brief Builds this frame's per-tile light lists from its depth.
         * BeginLighting does it if nobody did; passes that need the lists
         * earlier (the virtual shadow map) call it first.
         */
        void CullLights(const skr::Arc<CommandPool>& commandPool,
                        std::uint32_t                frameIndex) const;

        /// Per-tile light lists (valid after CullLights this frame).
        [[nodiscard]] vk::Buffer GetLightTileBuffer() const
        {
            return mLightCull.tiles ? mLightCull.tiles->Get() : vk::Buffer {};
        }
        [[nodiscard]] std::uint32_t GetLightTileCountX() const
        {
            return mLightCull.tileCountX;
        }

        void End(const skr::Arc<CommandPool> commandPool) const;

        void UpdateProjection(const ProjectionUniformBuffer& buffer,
                              std::uint32_t                  frameIndex) const;

        vk::DescriptorSet& GetDescriptorSet(std::uint32_t frameIndex)
        {
            return mDescriptorSets[frameIndex];
        }

        /// Set 0 of the lighting pass (lights, VSM, G-buffer). The froxel
        /// compute passes bind it too, so it is visible to the compute stage.
        [[nodiscard]] vk::DescriptorSetLayout GetLightingSetLayout() const
        {
            return mLightingSetLayout;
        }
        [[nodiscard]] vk::DescriptorSet GetLightingSet(
            std::uint32_t frameIndex) const
        {
            return mLightingSets[frameIndex];
        }

        /**
         * @brief Writes the lighting set's inputs that can change between
         * frames (SSAO and shadow-mask views, debug emissive copy).
         *
         * Cached: nothing is written while the views are unchanged. Call it
         * before any command buffer binds the lighting set outside the
         * lighting pass (the froxel volumetric compute does). Descriptor
         * writes to a set that a recording command buffer has bound
         * invalidate that command buffer.
         */
        void PrepareLightingSet(const skr::Arc<Image>& ssaoImage,
                                const skr::Arc<Image>& shadowMaskImage,
                                std::uint32_t          frameIndex) const;

        /**
         * @brief Binds the froxel volume (binding 28) for one frame in flight.
         *
         * Written only when the view changes (resize), like the SSAO binding:
         * the set is not rewritten every frame.
         */
        void SetVolumetricImage(std::uint32_t frameIndex, vk::ImageView view,
                                vk::Sampler sampler);

        skr::Arc<Buffer> GetUniformBuffer() { return mUniformBuffer; }

        std::size_t GetFramebufferCount() const { return mFramebuffers.size(); }

        vk::Framebuffer& GetFramebuffer(std::size_t index)
        {
            return mFramebuffers[index];
        }

        std::uint32_t GetCurrentSubpass() const { return mCurrentSubpass; }

        skr::Arc<Device>        mDevice;
        skr::Arc<WindowOptions> mWindowOptions;
        skr::Arc<Surface>       mSurface;

        vk::RenderPass mRenderPass;
        vk::RenderPass mLightingRenderPass;

      private:
        vk::PipelineLayout mVertexPipelineLayout;
        vk::PipelineLayout mFullscreenPipelineLayout;

        std::array<vk::Pipeline, 3> mPipelines;
        std::vector<vk::Pipeline>   mGBufferTechniques;

        skr::Arc<Buffer> mUniformBuffer;

        std::vector<vk::DescriptorSetLayout> mDescriptorSetLayouts;
        std::vector<vk::DescriptorSet>       mDescriptorSets;
        vk::DescriptorPool                   mDescriptorPool;

        std::vector<GBufferSlotImages> mSlotImages;

        std::vector<vk::Framebuffer> mFramebuffers;
        std::vector<vk::Framebuffer> mLightingFramebuffers;

        /// Debug-only prep before lighting: copies the emissive RT3 when the
        /// Emissive view is active, then clears RT3 so debug output is not
        /// added on top of the emissive term (lighting blends additively).
        void recordLightingDebugInputs(const vk::CommandBuffer& commandBuffer,
                                       std::uint32_t frameIndex) const;

        /// Allocates the per-slot emissive copies when the Emissive view is
        /// selected and frees them when it is left. While absent, binding 27
        /// points at the slot's albedo view (valid layout, never sampled), so
        /// the memory costs nothing outside that debug view.
        void syncEmissiveCopies() const;

        /// Per flight slot; empty unless the Emissive debug view is active.
        vk::Pipeline                         mImpostorPipeline;
        vk::PipelineLayout                   mImpostorLayout;
        vk::DescriptorSetLayout              mImpostorSetLayout;
        mutable std::vector<skr::Arc<Image>> mEmissiveCopies;
        EmissiveImageFactory                 mEmissiveFactory;

        const GBufferSlotImages& Slot(std::uint32_t frameIndex) const;

        vk::Extent2D mExtent;

        vk::DescriptorSetLayout        mLightingSetLayout;
        vk::DescriptorPool             mLightingDescriptorPool;
        std::vector<vk::DescriptorSet> mLightingSets;

        skr::Arc<MaterialDescriptorResources> mMaterialResources;
        skr::Arc<BoneMatrixResources>         mBoneResources;
        vk::Sampler                           mGbufferSampler;

        mutable bool                       mLabelActive              = false;
        mutable bool                       mLightingActive           = false;
        mutable bool                       mGeometryDescriptorsBound = false;
        mutable std::uint32_t              mCurrentSubpass = DefDepthPrePass;
        mutable std::vector<vk::ImageView> mBoundVolumetricViews;
        mutable std::vector<vk::Sampler>   mBoundVolumetricSamplers;
        mutable std::vector<vk::ImageView> mBoundSsaoViews;
        mutable std::vector<vk::ImageView> mBoundShadowMaskViews;

        LightCullResources mLightCull;
        /// Per flight slot: inverse projection + perspective flag recorded
        /// by UpdateProjection, consumed by the light culling dispatch.
        mutable std::vector<Mat4> mCullInvProjection;
        mutable std::vector<bool> mCullPerspective;
        mutable bool              mLightsCulled = false;

        static const char* GetSubpassLabel(std::uint32_t subpass);
        static DebugRegion GetSubpassRegion(std::uint32_t subpass);

        void BindGeometryDescriptors(const skr::Arc<CommandPool>& commandPool,
                                     std::uint32_t frameIndex) const;
    };

} // namespace FREYA_NAMESPACE
