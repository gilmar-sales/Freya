#pragma once

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/InstanceTransform.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Asset/SceneTransform.hpp"
#include "Freya/Core/CpuCullStats.hpp"
#include "Freya/Core/Gpu/HiZPyramid.hpp"
#include "Freya/Core/Gpu/ImpostorGpu.hpp"
#include "Freya/Core/Gpu/StaticCullBlocks.hpp"
#include "Freya/Core/Gpu/StaticInstanceStore.hpp"
#include "Freya/Core/Limits.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Debug/CullFrameDump.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include "Freya/Core/SpinLock.hpp"
#include "Freya/Internal/UploadStaging.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief One view to cull in a DispatchCullBatch call.
     *
     * Writes the draw list selected by `techniqueFilter`
     * (kTechniqueFilterAll = main list). Requests in a batch that target
     * distinct lists run concurrently on the GPU.
     */
    struct CullRequest
    {
        Mat4          viewProj { 1.0f };
        CullMode      mode            = CullMode::Camera;
        std::uint32_t techniqueFilter = kTechniqueFilterAll;
        /// Small objects with an impostor go to the impostor draw instead of
        /// the list. Set only by views that call GetImpostorDraw.
        bool impostors = false;
    };

    /**
     * @brief GPU-driven scene: TRS expand + Approach B MDI + frustum/Hi-Z +
     * LOD.
     *
     * Frame upload: BeginSceneInstances → Reserve → Upload (any thread) →
     * EndSceneInstances. ExpandTransforms fills model/prevModel before cull.
     *
     * GPU instance layout: [0, StaticBase) holds the static batches (see
     * StaticInstanceStore), [StaticBase, instanceCount) the per-frame upload.
     */
    class IndirectDrawSystem
    {
      public:
        /// Draw lists (and cull descriptor sets) per frame: main and one
        /// per material technique. (Shadows build their own draws in the
        /// virtual shadow map.)
        static constexpr std::uint32_t kCullSetsPerFrame =
            1u + kMaxMaterialTechniques;

        IndirectDrawSystem(
            const skr::Arc<Device>&                      device,
            const skr::Arc<CommandPool>&                 commandPool,
            const skr::Arc<MeshPool>&                    meshPool,
            const skr::Arc<MaterialDescriptorResources>& materials,
            std::uint32_t frameCount, vk::Pipeline cullPipeline,
            vk::PipelineLayout             cullPipelineLayout,
            vk::DescriptorSetLayout        cullSetLayout,
            vk::DescriptorPool             cullDescriptorPool,
            std::vector<vk::DescriptorSet> cullDescriptorSets,
            vk::Pipeline                   expandPipeline,
            vk::PipelineLayout             expandPipelineLayout,
            vk::DescriptorSetLayout        expandSetLayout,
            vk::DescriptorPool             expandDescriptorPool,
            std::vector<vk::DescriptorSet> expandDescriptorSets,
            skr::Arc<HiZPyramid> hiz, skr::Arc<Image> hizFallbackImage);

        ~IndirectDrawSystem();

        void BeginSceneInstances();
        void ReserveSceneInstances(std::uint32_t count);
        void UploadSceneInstances(std::span<const SceneInstanceUpload> uploads);
        /// Closes the upload in CPU memory. It reaches the GPU buffers at the
        /// next CommitSceneFrame.
        void FinishSceneInstances();
        /// FinishSceneInstances and CommitSceneFrame. The frame slot's previous
        /// work must have retired.
        void EndSceneInstances(std::uint32_t frameIndex);

        void CommitSceneFrame(std::uint32_t frameIndex);

        /// Coordinator thread only. Takes effect at the next EndSceneInstances
        /// or CommitSceneFrame. See Renderer::CreateStaticInstances.
        [[nodiscard]] StaticInstancesHandle CreateStaticInstances(
            std::span<const SceneInstanceUpload> instances);
        bool UpdateStaticInstances(
            StaticInstancesHandle                handle,
            std::span<const SceneInstanceUpload> instances);
        bool SetStaticInstancesVisible(StaticInstancesHandle handle,
                                       bool                  visible);
        bool DestroyStaticInstances(StaticInstancesHandle handle);

        /// Static revision as of the last sync (changes when a batch does).
        [[nodiscard]] std::uint64_t GetStaticRevision() const
        {
            return mStaticRevision;
        }

        void SyncMeshInfo();

        /// Coarse CPU culling of the static batches (off by default). Takes
        /// effect at the next EndSceneInstances or CommitSceneFrame.
        void SetCpuCulling(bool enabled) { mCpuCulling = enabled; }

        [[nodiscard]] bool IsCpuCullingEnabled() const { return mCpuCulling; }

        [[nodiscard]] CpuCullStats GetCpuCullStats() const;

        void SetCullView(const Vec3& cameraPos, vk::Extent2D screenSize);

        /// Cull LOD selection: screen diameter (px) for LOD0 and shrink/step.
        void SetMeshLodCull(float pixelRef, float step);

        void ResizeHiZ(vk::Extent2D extent);

        void BuildHiZ(const skr::Arc<Image>& depthImage, bool reverseZ);

        void DispatchCull(const Mat4& viewProj, CullMode mode,
                          bool          reverseZ        = false,
                          std::uint32_t techniqueFilter = kTechniqueFilterAll);

        /**
         * @brief Cull several views with one set of barriers.
         *
         * Zeroes every target list's counters, then records all dispatches
         * back to back between a single pre- and post-barrier, so the GPU
         * can overlap them instead of draining the pipeline per view.
         * Requests that hit the same draw list are split into successive
         * sub-batches (a list holds one view's survivors at a time).
         */
        void DispatchCullBatch(std::span<const CullRequest> requests,
                               bool                         reverseZ = false);

        void DispatchCullExact(const CullPushConstants& pc);

        /**
         * @brief Record the indirect draws of one list (two draw calls: the
         * single-sided and the double-sided range).
         *
         * With DrawCulling::BackfaceByMaterial the caller's pipeline must
         * enable VK_DYNAMIC_STATE_CULL_MODE; the cull mode is left at
         * eNone afterwards.
         */
        void ExecuteDraws(bool bindMaterials, vk::PipelineLayout pipelineLayout,
                          std::uint32_t techniqueFilter = kTechniqueFilterAll,
                          DrawCulling   culling         = DrawCulling::AsBound);

        /// The current frame's impostor draw, filled by the camera culls
        /// that allow impostors. Empty when there is no scene.
        [[nodiscard]] ImpostorDraw GetImpostorDraw() const;

        /// Waits for the GPU and returns the instances drawn as impostors.
        bool ReadbackImpostorSurvivors(std::uint32_t               frameIndex,
                                       std::vector<std::uint32_t>& outIds);

        /// Current frame's GPU scene buffers, for passes that build their
        /// own indirect draws (e.g. the virtual shadow map).
        struct SceneGpuView
        {
            vk::Buffer    meshInfo;
            vk::Buffer    meshLods;
            vk::Buffer    instances;
            vk::Buffer    transforms; ///< expanded InstanceTransforms
            std::uint32_t instanceCount = 0;
        };

        /// Records the transform expansion if this frame has not yet, and
        /// returns the buffers. instanceCount is 0 when there is no scene.
        [[nodiscard]] SceneGpuView PrepareSceneGpuView();

        /// Binds the expanded transforms (vertex binding 1, indexed by
        /// firstInstance) and the mesh pool geometry.
        void BindInstanceGeometry();

        void CaptureCullInputs(CullFrameSnapshot& out) const;

        bool ReadbackCullOutputs(std::uint32_t              frameIndex,
                                 std::uint32_t              techniqueFilter,
                                 std::uint32_t&             outDrawCount,
                                 std::vector<CullSurvivor>& outSurvivors);

        bool ReadbackCullOutputsAggregated(
            std::uint32_t frameIndex, std::uint32_t& outDrawCount,
            std::vector<CullSurvivor>& outSurvivors);

        bool CaptureHiZ(CullHiZDump& out);

        bool UploadHiZFromDump(const CullHiZDump& dump);

        [[nodiscard]] const CullPushConstants& GetLastCullPushConstants() const
        {
            return mLastCullPushConstants;
        }

        [[nodiscard]] std::uint32_t GetInstanceCount() const
        {
            return mInstanceCount;
        }

        [[nodiscard]] std::uint32_t GetBatchCount() const
        {
            return mInstanceCount;
        }

        [[nodiscard]] bool HasScene() const { return mInstanceCount > 0; }

        [[nodiscard]] std::uint32_t UsedTechniqueMask() const
        {
            return mUsedTechniqueMask;
        }

      private:
        struct UploadSortKey
        {
            std::uint32_t entityId    = 0;
            std::uint32_t uploadIndex = 0;
        };

        /// Mirrors ExpandTransforms.comp: expands the range
        /// [firstInstance, firstInstance + instanceCount).
        struct ExpandPushConstants
        {
            std::uint32_t instanceCount = 0;
            std::uint32_t prevCount     = 0;
            std::uint32_t firstInstance = 0;
            std::uint32_t _pad1         = 0;
        };

        /// Cull output: indirect commands whose firstInstance indexes the
        /// frame's sourceTransforms (bound as the per-instance vertex
        /// buffer), plus the two range counters. 20 B per instance.
        struct DrawListResources
        {
            skr::Arc<Buffer> indirect;
            skr::Arc<Buffer> drawCount;
        };

        struct FrameResources
        {
            skr::Arc<Buffer> sceneInstances;
            /// Expanded InstanceTransforms (GPU-written), read by draws.
            skr::Arc<Buffer> sourceTransforms;
            skr::Arc<Buffer> sourceTransformsTRS;
            /// [0] main, [1 + t] technique t, [1 + kMaxMaterialTechniques
            /// + s] shadow view s.
            std::array<DrawListResources, kCullSetsPerFrame> lists {};
            skr::Arc<Buffer>                                 impostorCommand;
            skr::Arc<Buffer>  impostorSurvivors; ///< uvec2 per instance
            vk::DescriptorSet impostorSet;
            std::uint32_t     capacity = 0;
            /// Regions of visibleStride bytes, {count, staticBase, ids...}:
            /// [0] is the identity {0, 0}, [1 + v] CPU culled view v.
            skr::Arc<Buffer> visibleStatics;
            std::uint32_t    visibleStride = 0;
            /// Static ranges copied into this frame, not yet expanded.
            std::vector<StaticRange> pendingStaticExpand;
        };

        struct BatchEntry
        {
            CullPushConstants pc;
            std::uint32_t     list = 0;
            std::uint32_t     view = 0; ///< region of visibleStatics
        };

        /// Distinct camera matrices culled on the CPU per frame; further
        /// ones test every instance on the GPU.
        static constexpr std::uint32_t kCpuCullViews = 4;

        struct CpuCullView
        {
            Mat4          viewProj { 1.0f };
            std::uint32_t visible = 0;
        };

        [[nodiscard]] static std::uint32_t listIndex(
            std::uint32_t techniqueFilter);

        void ensureCapacity(std::uint32_t instanceCount);
        void ensureCapacityForFrame(std::uint32_t frameIndex,
                                    std::uint32_t instanceCount);
        void ensurePrevCapacity(std::uint32_t instanceCount);
        [[nodiscard]] SceneInstance  instanceAt(std::uint32_t index) const;
        [[nodiscard]] SceneTransform transformAt(std::uint32_t index) const;
        void                         syncStatic();
        void                         syncCullBlocks();
        /// Region of visibleStatics to cull viewProj with.
        [[nodiscard]] std::uint32_t cpuCullView(const Mat4& viewProj);
        void dispatchExpand(std::uint32_t firstInstance, std::uint32_t count,
                            std::uint32_t prevCount);
        void updateCullDescriptors(std::uint32_t frameIndex);
        void updateExpandDescriptors(std::uint32_t frameIndex);
        void bumpCullDescVersion();
        void refreshCullDescriptorsIfNeeded();
        void uploadFrameBuffers();
        [[nodiscard]] CullPushConstants makeCullPushConstants(
            const Mat4& viewProj, CullMode mode, bool reverseZ,
            std::uint32_t techniqueFilter, bool impostors);
        void recordCullBatch(std::span<const BatchEntry> batch);
        void executeList(std::uint32_t list, bool bindMaterials,
                         vk::PipelineLayout pipelineLayout,
                         DrawCulling        culling);
        void ensureExpandedThisFrame();
        void beginFrameUpload(std::uint32_t frameIndex);
        void finalizeStagingToHost();

        [[nodiscard]] FrameResources&   currentFrame();
        [[nodiscard]] vk::DescriptorSet cullSetFor(std::uint32_t list) const;

        skr::Arc<Device>                      mDevice;
        skr::Arc<CommandPool>                 mCommandPool;
        skr::Arc<MeshPool>                    mMeshPool;
        skr::Arc<MaterialDescriptorResources> mMaterials;

        std::uint32_t     mFrameCount          = 1;
        std::uint32_t     mFrameIndex          = 0;
        std::uint64_t     mFrameSerial         = 0;
        std::uint64_t     mHiZMotionSerial     = ~std::uint64_t(0);
        bool              mHiZSafeForFrame     = false;
        bool              mHasLastCullViewProj = false;
        Mat4              mLastCullViewProj { 1.0f };
        CullPushConstants mLastCullPushConstants {};

        vk::Pipeline                   mCullPipeline;
        vk::PipelineLayout             mCullPipelineLayout;
        vk::DescriptorSetLayout        mCullSetLayout;
        vk::DescriptorPool             mCullDescriptorPool;
        std::vector<vk::DescriptorSet> mCullDescriptorSets;

        vk::Pipeline                   mExpandPipeline;
        vk::PipelineLayout             mExpandPipelineLayout;
        vk::DescriptorSetLayout        mExpandSetLayout;
        vk::DescriptorPool             mExpandDescriptorPool;
        std::vector<vk::DescriptorSet> mExpandDescriptorSets;

        skr::Arc<HiZPyramid> mHiZ;
        skr::Arc<Image>      mHizFallbackImage;
        StaticInstanceStore  mStatics;

        StaticCullBlocks mCullBlocks;
        /// Revisions mCullBlocks was built from; it is stale otherwise.
        std::uint64_t mBlocksStaticRevision = ~std::uint64_t(0);
        std::uint64_t mBlocksMeshRevision   = ~std::uint64_t(0);
        bool          mCpuCulling           = false;
        std::array<CpuCullView, kCpuCullViews> mCullViews {};
        std::uint32_t                          mCullViewCount = 0;
        std::vector<std::uint32_t>             mVisibleScratch;
        CpuCullStats                           mCpuCullStats {};

        vk::DescriptorSetLayout     mImpostorSetLayout;
        vk::DescriptorPool          mImpostorPool;
        skr::Arc<Buffer>            mImpostorBuffer; ///< ImpostorInfo table
        std::vector<ImpostorInfo>   mImpostorInfos;
        skr::Arc<Buffer>            mMeshInfoBuffer;
        skr::Arc<Buffer>            mMeshLodBuffer;
        skr::Arc<Buffer>            mPrevSourceTransforms;
        std::uint32_t               mPrevCapacity      = 0;
        std::uint32_t               mPrevInstanceCount = 0;
        std::vector<FrameResources> mFrames;

        std::vector<MeshInfo>    mMeshInfos;
        std::vector<MeshLodInfo> mMeshLods;
        /// Per-frame upload only; the static batches live in mStatics.
        std::vector<SceneInstance>  mSceneInstances;
        std::vector<SceneTransform> mSceneTransforms;
        std::vector<UploadSortKey>  mSortKeys;
        // Per-chunk partial results of the parallel finalize (reused).
        std::vector<std::uint32_t> mChunkFlags;
        std::vector<std::uint32_t> mChunkMasks;
        std::vector<std::uint32_t> mChunkCounts;

        UploadStaging<SceneInstanceUpload> mStagingUploads;
        bool                               mStagingOpen = false;

        // Per-frame upload (finalizeStagingToHost).
        std::uint32_t mDynamicCount         = 0;
        std::uint32_t mDynamicSingleSided   = 0;
        std::uint32_t mDynamicTechniqueMask = 0;

        // Photo of the static store, taken in syncStatic.
        std::uint32_t mStaticBase          = 0;
        std::uint32_t mSyncedStaticBase    = 0;
        std::uint32_t mStaticSingleSided   = 0;
        std::uint32_t mStaticTechniqueMask = 0;
        std::uint64_t mStaticRevision      = 0;
        std::uint64_t mSidednessRevision   = 0;

        std::uint32_t mInstanceCount = 0; ///< static base + dynamic count
        /// Draw split: [0, n) single-sided instances, the rest double-sided
        /// (static and dynamic together).
        std::uint32_t mSingleSidedCount  = 0;
        std::uint32_t mMeshInfoCapacity  = 0;
        std::uint32_t mMeshLodCapacity   = 0;
        std::uint64_t mMeshRevision      = 0;
        std::uint32_t mUsedTechniqueMask = 1u;
        bool          mExpandedThisFrame = false;

        std::uint64_t              mSceneVersion = 0;
        std::vector<std::uint64_t> mFrameSceneVersion;

        std::uint32_t              mCullDescVersion = 1;
        std::vector<std::uint32_t> mFrameCullDescVersion;
        bool                       mCullDescRefreshedThisFrame = false;

        Vec3         mCameraPos { 0.0f };
        vk::Extent2D mScreenSize { 1, 1 };
        float        mLodPixelRef = 128.0f;
        float        mLodStep     = 1.75f;
    };

} // namespace FREYA_NAMESPACE
