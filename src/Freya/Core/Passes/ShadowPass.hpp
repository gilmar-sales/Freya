#pragma once

#include <span>

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Passes/VirtualShadowMap.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"
#include "Freya/FreyaOptions.hpp"

#include <array>
#include <functional>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Shadow maps for spot and point lights, plus the owner of the
     * sun's virtual shadow map.
     *
     * Point cubes use VK multiview (one render pass / one draw for all
     * faces). Spots stay per-layer. The directional light is shadowed by
     * VirtualShadowMap, rendered after the geometry pass.
     */
    class ShadowPass
    {
      public:
        ShadowPass(
            const skr::Arc<Device>&              device,
            const skr::Arc<PhysicalDevice>&      physicalDevice,
            const skr::Arc<FreyaOptions>&        freyaOptions,
            const skr::Arc<BoneMatrixResources>& boneResources,
            vk::RenderPass                       renderPass,
            vk::RenderPass                       pointRenderPass,
            vk::PipelineLayout                   pipelineLayout,
            vk::Pipeline                         pipeline,
            vk::Pipeline                         pointPipeline,
            const std::vector<vk::Framebuffer>&  spotFramebuffers,
            vk::Image                            spotImage,
            MemoryAllocation                     spotMemory,
            vk::ImageView                        spotArrayView,
            const std::vector<vk::ImageView>&    spotLayerViews,
            vk::Image                            pointImage,
            MemoryAllocation                     pointMemory,
            vk::ImageView                        pointArrayView,
            const std::vector<vk::ImageView>&    pointSlotViews,
            const std::vector<vk::Framebuffer>&  pointFramebuffers,
            const skr::Arc<Buffer>&              uniformBuffer,
            vk::Sampler                          compareSampler,
            vk::DescriptorSetLayout              shadowUboSetLayout,
            vk::DescriptorPool                   shadowUboPool,
            std::vector<vk::DescriptorSet>
                          shadowUboSets,
            std::uint32_t maxSpotShadows,
            std::uint32_t maxPointShadows);

        ~ShadowPass();

        ShadowPass(const ShadowPass&)            = delete;
        ShadowPass& operator=(const ShadowPass&) = delete;

        void StealResourcesFrom(ShadowPass& other);

        void Update(const LightService& lights,
                    const glm::mat4&    cameraView,
                    const glm::mat4&    cameraProj,
                    const glm::vec3&    cameraPos,
                    float               nearPlane,
                    float               drawDistance,
                    std::uint32_t       frameIndex);

        /// One shadow view to cull: its light view-projection and the
        /// dedicated draw list it fills (see ShadowListFor*).
        struct CullView
        {
            glm::mat4     viewProj { 1.0f };
            std::uint32_t list = 0;
        };

        using CullViewsFn = std::function<void(std::span<const CullView>)>;
        using DrawListFn  = std::function<void(std::uint32_t list)>;

        /// Shadow draw lists: [0, kMaxSpotShadows) spots, then points.
        /// Matches kShadowDrawLists in IndirectDrawSystem.
        [[nodiscard]] static constexpr std::uint32_t ShadowListForSpot(
            const std::uint32_t spot)
        {
            return spot;
        }
        [[nodiscard]] static constexpr std::uint32_t ShadowListForPoint(
            const std::uint32_t point)
        {
            return kMaxSpotShadows + point;
        }

        /**
         * @brief Renders every shadow map that needs it this frame.
         *
         * All views that will draw are handed to `cullViews` at once (one
         * culling batch, each view into its own list); `drawScene(list)`
         * then records that view's draws inside its render pass. No
         * compute/graphics round trip per light.
         */
        void Render(const skr::Arc<CommandPool>& commandPool,
                    const CullViewsFn&           cullViews,
                    const DrawListFn&            drawScene) const;

        /// Sun shadows: a virtual shadow map, rendered after the geometry
        /// pass (it needs the frame's depth). Spot/point use shadow maps.
        void SetVirtualShadowMap(skr::Arc<VirtualShadowMap> vsm)
        {
            mVsm = std::move(vsm);
        }

        [[nodiscard]] const skr::Arc<VirtualShadowMap>& GetVirtualShadowMap()
            const
        {
            return mVsm;
        }

        skr::Arc<Buffer> GetUniformBuffer() const { return mUniformBuffer; }

        [[nodiscard]] std::uint64_t GetUniformBufferOffset(
            std::uint32_t frameIndex) const
        {
            return static_cast<std::uint64_t>(frameIndex) *
                   sizeof(ShadowUniformBuffer);
        }

        vk::ImageView GetSpotView() const { return mSpotArrayView; }
        vk::ImageView GetPointView() const { return mPointArrayView; }
        vk::Sampler   GetCompareSampler() const { return mCompareSampler; }

        std::uint32_t GetMaxSpotShadows() const { return mMaxSpotShadows; }
        std::uint32_t GetMaxPointShadows() const { return mMaxPointShadows; }
        bool          HasSpotShadows() const { return mMaxSpotShadows > 0; }
        bool          HasPointShadows() const { return mMaxPointShadows > 0; }

        [[nodiscard]] vk::PipelineLayout GetPipelineLayout() const
        {
            return mPipelineLayout;
        }

      private:
        glm::mat4 computeSpotViewProj(const Light& light) const;

        glm::mat4 computePointFaceViewProj(
            const glm::vec3& position, float far, std::uint32_t face) const;

        glm::mat4 computePointCullViewProj(const glm::vec3& position,
                                           float            far) const;

        void renderSpots(const skr::Arc<CommandPool>& commandPool,
                         const DrawListFn&            drawScene) const;

        void renderPoints(const skr::Arc<CommandPool>& commandPool,
                          const DrawListFn&            drawScene) const;

        void destroyGpuResources();
        void bindBoneDescriptorSet(vk::CommandBuffer commandBuffer) const;
        void bindShadowUboSet(vk::CommandBuffer commandBuffer) const;

        skr::Arc<Device>              mDevice;
        skr::Arc<PhysicalDevice>      mPhysicalDevice;
        skr::Arc<FreyaOptions>        mFreyaOptions;
        skr::Arc<BoneMatrixResources> mBoneResources;
        std::uint32_t                 mFrameIndex = 0;

        vk::RenderPass     mRenderPass;      ///< Spot (no multiview)
        vk::RenderPass     mPointRenderPass; ///< Point cube multiview
        vk::PipelineLayout mPipelineLayout;
        vk::Pipeline       mPipeline;      ///< Spot (HW depth)
        vk::Pipeline       mPointPipeline; ///< Point cube multiview

        vk::Image                    mSpotImage;
        MemoryAllocation             mSpotMemory = {};
        vk::ImageView                mSpotArrayView;
        std::vector<vk::ImageView>   mSpotLayerViews;
        std::vector<vk::Framebuffer> mSpotFramebuffers;

        vk::Image                    mPointImage;
        MemoryAllocation             mPointMemory = {};
        vk::ImageView                mPointArrayView;
        std::vector<vk::ImageView>   mPointSlotViews;
        std::vector<vk::Framebuffer> mPointFramebuffers;

        skr::Arc<Buffer>           mUniformBuffer;
        skr::Arc<VirtualShadowMap> mVsm;
        vk::Sampler                mCompareSampler;

        vk::DescriptorSetLayout        mShadowUboSetLayout = VK_NULL_HANDLE;
        vk::DescriptorPool             mShadowUboPool      = VK_NULL_HANDLE;
        std::vector<vk::DescriptorSet> mShadowUboSets;

        std::uint32_t mMaxSpotShadows;
        std::uint32_t mMaxPointShadows;
        std::uint32_t mResolution;
        std::uint32_t mSpotResolution  = 1;
        std::uint32_t mPointResolution = 1;

        ShadowUniformBuffer mShadowData {};
        std::uint32_t       mActiveSpotCount  = 0;
        std::uint32_t       mActivePointCount = 0;

        /// Temporal point cubes: skip when light pos/range stable.
        std::array<bool, MAX_POINT_SHADOWS>          mPointNeedRedraw {};
        mutable std::array<bool, MAX_POINT_SHADOWS>  mPointNeedClear {};
        mutable std::array<bool, MAX_POINT_SHADOWS>  mPointHasContent {};
        std::array<bool, MAX_POINT_SHADOWS>          mPointHasLast {};
        std::array<glm::vec4, MAX_POINT_SHADOWS>     mLastPointPosFar {};
        std::array<std::uint32_t, MAX_POINT_SHADOWS> mPointUpdateAge {};
    };

} // namespace FREYA_NAMESPACE
