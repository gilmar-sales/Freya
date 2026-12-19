#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Passes/VirtualShadowMapLayout.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    class IndirectDrawSystem;

    /**
     * @brief Virtual shadow maps for every shadowed light.
     *
     * The sun gets kVsmLevelCount clipmap levels centered on the camera;
     * each shadowed spot light one perspective view and each point light
     * six (cube faces), with a mip chain of page grids, up to
     * kVsmMaxLocalViews views chosen by distance to the camera. All levels
     * share one page table and one physical page pool.
     *
     * Every frame the visible pixels request the pages they need; requested
     * pages get a physical page and are rendered once, then stay cached
     * until they scroll out, go unused, their light changes, or a caster
     * moves over them. Casters are rasterized only inside the dirty pages
     * of each level (one indirect draw for all levels).
     *
     * Needs the frame's depth, G-buffer normal and light tiles, so it runs
     * after the geometry pass and the light culling, before lighting.
     */
    class VirtualShadowMap
    {
      public:
        VirtualShadowMap(const skr::Arc<Device>&               device,
                         const skr::Arc<WindowOptions>&         options,
                         const skr::Arc<skr::ServiceProvider>& serviceProvider,
                         const skr::Arc<BoneMatrixResources>&  boneResources,
                         const skr::Arc<MaterialDescriptorResources>& materials,
                         std::uint32_t physicalPages);

        ~VirtualShadowMap();

        VirtualShadowMap(const VirtualShadowMap&)            = delete;
        VirtualShadowMap& operator=(const VirtualShadowMap&) = delete;

        /**
         * @brief Picks the shadowed lights for this frame: the first
         * shadow-casting directional light, and the spot / point lights
         * closest to the camera that fit the local view budget.
         */
        void SetLights(const LightService& lights, const glm::vec3& cameraPos,
                       bool shadowsEnabled);

        /// Rebind just the retired frame slot before any lighting consumer.
        void PrepareFrame(vk::CommandBuffer cb, vk::DescriptorSet lighting,
                          std::uint32_t frameIndex);
        [[nodiscard]] VsmStats Stats() const { return mStats; }

        /// Drops every cached page (next Render re-renders what it needs).
        void InvalidateAll() { mResetPending = true; }

        /// Light tiles of the frame (DeferredCompressedPass::CullLights).
        struct LightInputs
        {
            vk::DescriptorBufferInfo lightData; ///< GpuLight array
            vk::Buffer               tiles;
            std::uint32_t            tileCountX = 0;
        };

        void Render(const skr::Arc<CommandPool>& commandPool,
                    IndirectDrawSystem&          indirect,
                    const skr::Arc<Image>&       depthImage,
                    const skr::Arc<Image>&       normalImage,
                    const LightInputs& lightInputs, const glm::mat4& view,
                    const glm::mat4& projection, vk::Extent2D extent,
                    bool reverseZ, std::uint32_t frameIndex);

        [[nodiscard]] vk::DescriptorBufferInfo UniformInfo(
            std::uint32_t frameIndex) const;
        [[nodiscard]] vk::DescriptorBufferInfo LevelsInfo(
            std::uint32_t frameIndex) const;
        [[nodiscard]] vk::DescriptorBufferInfo LightViewsInfo(
            std::uint32_t frameIndex) const;
        [[nodiscard]] vk::DescriptorBufferInfo PageTableInfo() const;
        [[nodiscard]] vk::ImageView PoolView() const { return mPool->view; }
        /// Nearest sampler for gathering the pool (layout GENERAL).
        [[nodiscard]] vk::Sampler PoolSampler() const { return mSampler; }

        [[nodiscard]] std::uint32_t PoolPages() const { return mPoolPages; }

        /// Local views in use this frame (debug / stats).
        [[nodiscard]] std::uint32_t ActiveLocalViews() const;

      private:
        /// Owner of a local view slot.
        struct LocalView
        {
            std::uint32_t lightId = kVsmNoView; ///< kVsmNoView = free
            std::uint32_t face    = 0;
            bool          reset   = true;
        };

        /// Shadow-relevant state of a light with local views.
        struct LocalLight
        {
            std::uint32_t lightId = 0;
            std::uint32_t base    = 0; ///< first view slot
            std::uint32_t views   = 0; ///< 1 spot, 6 point
            glm::vec3     position {};
            glm::vec3     direction {};
            float         outerCutoff = 0.0f;
            float         range       = 0.0f;
        };

        void createBuffers();
        struct Pool
        {
            skr::Arc<Device> device;
            vk::Image        image;
            MemoryAllocation memory {};
            vk::ImageView    view;
            ~Pool();
        };
        void createPool(std::uint32_t pages);
        void allocatePool(std::uint32_t pages);
        void transitionPool(vk::CommandBuffer cb);
        void initPoolLayout(skr::ServiceProvider& serviceProvider);
        void createDescriptors();
        void createPipelines(skr::ServiceProvider& serviceProvider);
        void writeFrameDescriptors(IndirectDrawSystem&    indirect,
                                   const skr::Arc<Image>& depthImage,
                                   const skr::Arc<Image>& normalImage,
                                   const LightInputs&     lightInputs,
                                   std::uint32_t          frameIndex);
        void writeLevels(const glm::vec2& cameraLight,
                         const glm::mat4& lightView,
                         std::uint32_t    frameIndex);
        void dispatch(vk::CommandBuffer cb, std::uint32_t mode,
                      std::uint32_t groupsX, std::uint32_t groupsY,
                      std::uint32_t frameIndex) const;

        skr::Arc<Device>                      mDevice;
        skr::Arc<WindowOptions>                mOptions;
        skr::Arc<BoneMatrixResources>         mBones;
        skr::Arc<MaterialDescriptorResources> mMaterials;
        std::uint32_t                         mFrameCount = 1;
        std::uint32_t                         mPoolPages  = 0;
        std::uint32_t                         mMaxDraws   = 0;

        // Sun.
        bool          mHasLight = false;
        glm::vec3     mLightDir { 0.0f, -1.0f, 0.0f };
        glm::vec3     mLastLightDir { 0.0f };
        std::uint32_t mLightId = 0;

        // Spot / point views.
        std::uint64_t                            mViewMask = 0;
        std::array<LocalView, kVsmMaxLocalViews> mViews {};
        std::vector<LocalLight>                  mLocalLights;
        std::vector<std::uint32_t>               mLightViews; ///< by id

        /// Resolution bias (log2) raised while the page pool runs out and
        /// eased back when it has room, so pages never go missing for long.
        float         mPoolLodBias       = 0.0f;
        bool          mResetPending      = true;
        std::uint32_t mLastInstanceCount = ~0u;
        std::uint32_t mFrameCounter      = 0;

        skr::Arc<Buffer> mUniforms;       ///< VsmUniformBuffer ring
        skr::Arc<Buffer> mLevels;         ///< VsmLevelGpu ring
        skr::Arc<Buffer> mLightViewTable; ///< light id -> view ring
        skr::Arc<Buffer> mPageTable;
        skr::Arc<Buffer> mPageAbs;
        skr::Arc<Buffer> mPageLastUsed;
        skr::Arc<Buffer> mRequests;
        skr::Arc<Buffer> mFreeList;
        skr::Arc<Buffer> mState;
        skr::Arc<Buffer> mDirtyList;
        skr::Arc<Buffer> mDraws;
        skr::Arc<Buffer> mDrawRecords;
        skr::Arc<Buffer> mStatsReadback; ///< VsmState head per frame

        skr::Arc<Pool> mPool;
        // An old image lives until every frame referencing it has retired.
        std::vector<skr::Arc<Pool>> mFramePools;
        VsmSettings                 mSettings {};
        VsmStats                    mStats {};
        std::vector<VsmStats>       mPendingStats;
        vk::Sampler                 mSampler;

        vk::DescriptorSetLayout        mSetLayout;
        vk::DescriptorPool             mDescriptorPool;
        std::vector<vk::DescriptorSet> mSets;

        vk::PipelineLayout          mComputeLayout;
        std::array<vk::Pipeline, 8> mComputePipelines {};
        vk::PipelineLayout          mRasterLayout;
        vk::Pipeline                mRasterPipeline;
        vk::RenderPass              mRenderPass;
        vk::Framebuffer             mFramebuffer;
    };

} // namespace FREYA_NAMESPACE
