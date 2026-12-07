#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Core/Passes/VirtualShadowMapLayout.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/FreyaOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    class IndirectDrawSystem;

    /**
     * @brief Virtual shadow map for the directional light.
     *
     * kVsmLevelCount clipmap levels centered on the camera, each a
     * kVsmVirtualSize^2 virtual depth map in kVsmPageSize^2 pages. Every
     * frame the visible pixels request the pages they need; requested pages
     * get a physical page from a fixed pool and are rendered once, then
     * stay cached until they scroll out, go unused, or a caster moves over
     * them. Casters are rasterized only inside the dirty pages of each
     * level (one indirect draw for all levels).
     *
     * Needs the frame's depth and G-buffer normal, so it runs after the
     * geometry pass and before lighting.
     */
    class VirtualShadowMap
    {
      public:
        VirtualShadowMap(
            const skr::Arc<Device>&                      device,
            const skr::Arc<FreyaOptions>&                options,
            const skr::Arc<skr::ServiceProvider>&        serviceProvider,
            const skr::Arc<BoneMatrixResources>&         boneResources,
            const skr::Arc<MaterialDescriptorResources>& materials,
            std::uint32_t                                physicalPages);

        ~VirtualShadowMap();

        VirtualShadowMap(const VirtualShadowMap&)            = delete;
        VirtualShadowMap& operator=(const VirtualShadowMap&) = delete;

        /// The shadow-casting directional light, or nullptr for none.
        void SetLight(const Light* sun, std::uint32_t lightId);

        /// Drops every cached page (next Render re-renders what it needs).
        void InvalidateAll() { mResetPending = true; }

        void Render(const skr::Arc<CommandPool>& commandPool,
                    IndirectDrawSystem&          indirect,
                    const skr::Arc<Image>&       depthImage,
                    const skr::Arc<Image>&       normalImage,
                    const glm::mat4& view, const glm::mat4& projection,
                    vk::Extent2D extent, bool reverseZ,
                    std::uint32_t frameIndex);

        [[nodiscard]] vk::DescriptorBufferInfo UniformInfo(
            std::uint32_t frameIndex) const;
        [[nodiscard]] vk::DescriptorBufferInfo PageTableInfo() const;
        [[nodiscard]] vk::ImageView            PoolView() const
        {
            return mPoolView;
        }
        /// Nearest sampler for gathering the pool (layout GENERAL).
        [[nodiscard]] vk::Sampler PoolSampler() const { return mSampler; }

        /// Pool pages that could not be allocated last frame (debug).
        [[nodiscard]] std::uint32_t PoolPages() const { return mPoolPages; }

      private:
        void createBuffers();
        void createPool();
        void initPoolLayout(skr::ServiceProvider& serviceProvider);
        void createDescriptors();
        void createPipelines(skr::ServiceProvider& serviceProvider);
        void writeFrameDescriptors(IndirectDrawSystem&    indirect,
                                   const skr::Arc<Image>& depthImage,
                                   const skr::Arc<Image>& normalImage,
                                   std::uint32_t          frameIndex);
        void dispatch(vk::CommandBuffer cb, std::uint32_t mode,
                      std::uint32_t groupsX, std::uint32_t groupsY,
                      std::uint32_t frameIndex) const;

        skr::Arc<Device>                      mDevice;
        skr::Arc<FreyaOptions>                mOptions;
        skr::Arc<BoneMatrixResources>         mBones;
        skr::Arc<MaterialDescriptorResources> mMaterials;
        std::uint32_t                         mFrameCount = 1;
        std::uint32_t                         mPoolPages  = 0;
        std::uint32_t                         mMaxDraws   = 0;

        // Light state.
        bool          mHasLight = false;
        glm::vec3     mLightDir { 0.0f, -1.0f, 0.0f };
        glm::vec3     mLastLightDir { 0.0f };
        std::uint32_t mLightId = 0;
        bool          mResetPending   = true;
        std::uint32_t mLastInstanceCount = ~0u;
        std::uint32_t mFrameCounter      = 0;

        skr::Arc<Buffer> mUniforms; ///< VsmUniformBuffer ring
        skr::Arc<Buffer> mPageTable;
        skr::Arc<Buffer> mPageAbs;
        skr::Arc<Buffer> mPageLastUsed;
        skr::Arc<Buffer> mRequests;
        skr::Arc<Buffer> mFreeList;
        skr::Arc<Buffer> mState;
        skr::Arc<Buffer> mDirtyList;
        skr::Arc<Buffer> mDraws;
        skr::Arc<Buffer> mDrawRecords;

        vk::Image        mPool;
        MemoryAllocation mPoolMemory {};
        vk::ImageView    mPoolView;
        vk::Sampler      mSampler;

        vk::DescriptorSetLayout        mSetLayout;
        vk::DescriptorPool             mDescriptorPool;
        std::vector<vk::DescriptorSet> mSets;

        vk::PipelineLayout                      mComputeLayout;
        std::array<vk::Pipeline, 8>             mComputePipelines {};
        vk::PipelineLayout                      mRasterLayout;
        vk::Pipeline                            mRasterPipeline;
        vk::RenderPass                          mRenderPass;
        vk::Framebuffer                         mFramebuffer;
    };

} // namespace FREYA_NAMESPACE
