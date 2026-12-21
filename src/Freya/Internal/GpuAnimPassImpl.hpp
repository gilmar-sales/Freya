#pragma once

#include "Freya/Core/Gpu/GpuAnimCacheLayout.hpp"
#include "Freya/Core/Gpu/GpuAnimPass.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Internal/FrameUploadLayout.hpp"
#include "Freya/Internal/UploadStaging.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    class GpuAnimPass::Impl
    {
      public:
        Impl(const skr::Arc<Device>&              device,
             const skr::Arc<BoneMatrixResources>& boneResources,
             vk::PipelineLayout                   pipelineLayout,
             vk::Pipeline                         pipeline,
             vk::DescriptorSetLayout              animSetLayout,
             vk::DescriptorPool                   animPool,
             vk::DescriptorSet                    animSet,
             const skr::Arc<Buffer>&              parentsBuffer,
             const skr::Arc<Buffer>&              invBindBuffer,
             const skr::Arc<Buffer>&              skeletonHeaderBuffer,
             const skr::Arc<Buffer>&              clipHeaderBuffer,
             const skr::Arc<Buffer>&              jointsBuffer,
             const skr::Arc<Buffer>&              instanceBuffer,
             const skr::Arc<Buffer>&              boneMaskBuffer,
             const skr::Arc<Buffer>&              restJointsBuffer,
             const skr::Arc<Buffer>&              localScratchBuffer,
             const skr::Arc<Buffer>&              globalScratchBuffer,
             const skr::Arc<Buffer>&              readbackBuffer,
             const skr::Arc<Buffer>&              extractRingBuffer,
             std::uint32_t                        frameCount,
             bool                                 quantizedJoints,
             const GpuAnimCacheLayout&            cacheLayout);

        ~Impl();

        void SetEnabled(const bool enabled) { mEnabled = enabled; }
        [[nodiscard]] bool IsEnabled() const { return mEnabled; }
        [[nodiscard]] bool UsesQuantizedJoints() const
        {
            return mQuantizedJoints;
        }
        [[nodiscard]] std::uint32_t MaxBakedJoints() const
        {
            return mSampleCapacity;
        }
        [[nodiscard]] std::uint32_t ClipCapacity() const
        {
            return mClipCapacity;
        }

        void SetCopyPrevBones(const bool enabled) { mCopyPrevBones = enabled; }

        void SetRigIndices(
            const std::uint32_t lookJoint, const std::uint32_t ikRoot,
            const std::uint32_t ikMid, const std::uint32_t ikTip,
            const std::uint32_t rootJoint, const Vec3 lookLocalForward,
            const float lookMaxYawRad, const float lookMaxPitchRad);

        void SetLookClamp(const float maxYawRad, const float maxPitchRad)
        {
            mLookMaxYawRad   = maxYawRad;
            mLookMaxPitchRad = maxPitchRad;
        }

        [[nodiscard]] std::uint32_t GetDefaultLookJoint() const
        {
            return mLookJoint;
        }
        [[nodiscard]] std::uint32_t GetDefaultIkRoot() const { return mIkRoot; }
        [[nodiscard]] std::uint32_t GetDefaultIkMid() const { return mIkMid; }
        [[nodiscard]] std::uint32_t GetDefaultIkTip() const { return mIkTip; }
        [[nodiscard]] Vec3          GetDefaultLookLocalForward() const
        {
            return mLookLocalForward;
        }
        [[nodiscard]] float GetDefaultLookMaxYaw() const
        {
            return mLookMaxYawRad;
        }
        [[nodiscard]] float GetDefaultLookMaxPitch() const
        {
            return mLookMaxPitchRad;
        }

        void SetJointExtractList(std::span<const GpuJointExtractRequest> reqs);
        bool PollJointExtract(std::uint32_t frameIndex,
                              std::span<GpuJointExtractSample>
                                             out,
                              std::uint32_t* outCount) const;
        bool PollTiming(std::uint32_t        frameIndex,
                        GpuAnimTimingSample& out) const;
        [[nodiscard]] bool HasTimestampQueries() const
        {
            return static_cast<bool>(mTimestampPool);
        }

        void UploadSkeleton(const GpuSkeletonPack& skeleton);
        [[nodiscard]] std::uint32_t FindSkeletonSlot(std::uint64_t key) const;
        [[nodiscard]] std::uint32_t EnsureSkeletonResident(
            std::uint64_t key, const GpuSkeletonPack& skeleton,
            std::uint32_t rootJoint);
        void PinSkeletonSlot(std::uint32_t slot, bool pinned);
        [[nodiscard]] std::uint32_t ResidentSkeletonCount() const;

        GpuBakeUploadResult UploadBakesChecked(const GpuBakePack& pack);
        void                UploadBakes(const GpuBakePack& pack);
        void                ResetClipCache();
        bool UploadClipSlot(std::uint32_t slot, std::uint64_t key,
                            const BakedClip& clip);
        [[nodiscard]] GpuClipResult TryEnsureClipResident(
            std::uint64_t key, const BakedClip& clip);
        [[nodiscard]] std::uint32_t EnsureClipResident(std::uint64_t    key,
                                                       const BakedClip& clip);
        void PinClipSlot(std::uint32_t slot, bool pinned);
        void TouchClipSlot(std::uint32_t slot);
        void EvictClipSlot(std::uint32_t slot);
        [[nodiscard]] std::uint32_t FindClipSlot(std::uint64_t key) const;
        [[nodiscard]] std::uint32_t JointsPerClipSlot() const;
        [[nodiscard]] std::uint32_t ResidentClipCount() const;
        void CaptureDebugSnapshot(GpuAnimDebugSnapshot& out) const;
        void RetireFrameSlot(std::uint32_t frameIndex) const;

        struct PackedClip
        {
            std::vector<GpuFloatJoint> floats;
            std::vector<GpuQuantJoint> quants;
        };
        [[nodiscard]] PackedClip    PackForPool(const BakedClip& clip) const;
        [[nodiscard]] std::uint64_t PackedBytes(const PackedClip& p) const;
        void WriteSamplesUnlocked(const PackedClip& packed,
                                  std::uint32_t     sampleBase);
        void WriteHeaderUnlocked(std::uint32_t header, const GpuClipHeader& h);
        void ClearHeaderUnlocked(std::uint32_t header);
        void ResetClipCacheUnlocked();
        void ReleasePendingLeasesUnlocked() const;
        void ReleaseSlotLeasesUnlocked(std::uint32_t slot) const;
        void CountRejectUnlocked(GpuClipOutcome outcome) const;

        [[nodiscard]] std::uint32_t FindSkeletonSlotUnlocked(
            std::uint64_t key) const;
        void TouchSkeletonSlotUnlocked(std::uint32_t slot);
        void EvictSkeletonSlotUnlocked(std::uint32_t slot);
        bool UploadSkeletonSlotUnlocked(std::uint32_t          slot,
                                        std::uint64_t          key,
                                        const GpuSkeletonPack& skeleton,
                                        std::uint32_t          rootJoint);
        void WriteSkeletonHeaderUnlocked(std::uint32_t slot,
                                         std::uint32_t jointCount,
                                         std::uint32_t rootJoint);

        void UploadBoneMask(std::span<const float> weights);
        void UploadRestJoints(std::span<const GpuFloatJoint> joints);
        void UploadRestJoints(std::span<const GpuQuantJoint> joints);
        // clang-format off
        void UploadRestJoints(
            std::uint32_t skeletonSlot, std::span<const GpuFloatJoint> joints);
        void UploadRestJoints(
            std::uint32_t skeletonSlot, std::span<const GpuQuantJoint> joints);
        // clang-format on
        void BeginInstanceUploads();
        void ReserveInstanceUploads(std::uint32_t count);
        void UploadInstanceUploads(std::span<const GpuAnimInstance> instances);
        void EndInstanceUploads();
        void UploadInstances(std::span<const GpuAnimInstance> instances);
        [[nodiscard]] std::uint32_t GetInstanceCount() const
        {
            return mInstanceCount;
        }

        void Dispatch(const skr::Arc<CommandPool>& commandPool,
                      std::uint32_t                frameIndex) const;
        void DispatchImmediate(const skr::Arc<CommandPool>& commandPool,
                               std::uint32_t                frameIndex) const;
        bool ReadbackBones(const skr::Arc<CommandPool>& commandPool,
                           std::uint32_t                frameIndex,
                           std::uint32_t                boneOffset,
                           std::uint32_t                count,
                           std::span<Mat4>
                               out) const;

        void recordCompute(vk::CommandBuffer commandBuffer,
                           std::uint32_t     frameIndex) const;
        void recordJointExtract(vk::CommandBuffer commandBuffer,
                                std::uint32_t     frameIndex) const;
        void createTimestampPool();
        void writeTimestamp(vk::CommandBuffer         commandBuffer,
                            std::uint32_t             queryIndex,
                            vk::PipelineStageFlagBits stage) const;

        [[nodiscard]] std::uint32_t extractSlot(std::uint32_t frameIndex) const
        {
            return mFrameCount == 0 ? 0u : (frameIndex % mFrameCount);
        }

        [[nodiscard]] std::uint32_t timestampQueryBase(
            std::uint32_t frameIndex) const
        {
            return extractSlot(frameIndex) *
                   GpuAnimPass::kTimestampQueriesPerSlot;
        }

        [[nodiscard]] vk::DeviceSize extractSlotBytes() const
        {
            return static_cast<vk::DeviceSize>(GpuAnimPass::kMaxExtractJoints) *
                   sizeof(Mat4);
        }

        struct PushConstants
        {
            std::uint32_t instanceCount = 0;
            std::uint32_t jointCount    = 0; ///< unused (legacy PC size)
            std::uint32_t rootJoint     = 0xffffffffu; ///< unused
            std::uint32_t _pad0         = 0;
        };

        skr::Arc<Device>              mDevice;
        skr::Arc<BoneMatrixResources> mBoneResources;
        vk::PipelineLayout            mPipelineLayout;
        vk::Pipeline                  mPipeline;
        vk::DescriptorSetLayout       mAnimSetLayout;
        vk::DescriptorPool            mAnimPool;
        vk::DescriptorSet             mAnimSet;

        skr::Arc<Buffer>  mParentsBuffer;
        skr::Arc<Buffer>  mInvBindBuffer;
        skr::Arc<Buffer>  mSkeletonHeaderBuffer;
        skr::Arc<Buffer>  mClipHeaderBuffer;
        skr::Arc<Buffer>  mJointsBuffer;
        skr::Arc<Buffer>  mInstanceBuffer;
        FrameUploadLayout mInstanceLayout;
        skr::Arc<Buffer>  mBoneMaskBuffer;
        skr::Arc<Buffer>  mRestJointsBuffer;
        skr::Arc<Buffer>  mLocalScratchBuffer;
        skr::Arc<Buffer>  mGlobalScratchBuffer;
        skr::Arc<Buffer>  mReadbackBuffer;
        skr::Arc<Buffer>  mExtractRingBuffer;

        bool          mEnabled          = false;
        bool          mCopyPrevBones    = true;
        bool          mQuantizedJoints  = true;
        std::uint32_t mInstanceCount    = 0;
        std::uint32_t mJointCount       = 0; ///< slot 0 joints (debug/readback)
        std::uint32_t mFrameCount       = 1;
        std::uint32_t mLookJoint        = 0xffffffffu;
        std::uint32_t mIkRoot           = 0;
        std::uint32_t mIkMid            = 0;
        std::uint32_t mIkTip            = 0;
        std::uint32_t mRootJoint        = 0xffffffffu;
        Vec3          mLookLocalForward = { 0.f, 0.f, 1.f };
        float         mLookMaxYawRad    = 1.2f;
        float         mLookMaxPitchRad  = 0.8f;

        UploadStaging<GpuAnimInstance>   mInstanceUploads;
        std::span<const GpuAnimInstance> mInstanceStaging;
        bool                             mInstanceStagingOpen = false;

        struct SkeletonSlotMeta
        {
            std::uint64_t key       = 0;
            bool          resident  = false;
            bool          pinned    = false;
            std::uint64_t lastTouch = 0;
            std::uint32_t joints    = 0;
            std::uint32_t rootJoint = 0xffffffffu;
        };

        // Clip cache: table, counters and leases are guarded by mClipCacheLock.
        // Header index == clip index used by instances. Index mClipCapacity is
        // the zeroed null header for inactive or unresolved channels.
        std::uint32_t                                   mClipCapacity   = 0;
        std::uint32_t                                   mSampleCapacity = 0;
        std::uint32_t                                   mSampleStride   = 0;
        mutable ClipResidencyTable                      mClips;
        mutable GpuAnimCacheCounters                    mCounters;
        mutable std::vector<std::vector<std::uint32_t>> mSlotLeases;
        mutable std::vector<std::uint32_t>              mPendingLeases;
        mutable SpinLock                                mClipCacheLock;
        std::vector<GpuAnimInstance>                    mSanitizedInstances;

        std::array<SkeletonSlotMeta, GpuAnimPass::kMaxSkeletons>
                         mSkeletonSlots {};
        std::uint64_t    mSkeletonTouchClock = 1;
        mutable SpinLock mSkeletonCacheLock;

        std::vector<GpuJointExtractRequest> mExtractRequests;
        mutable std::vector<std::vector<GpuJointExtractRequest>> mExtractMeta;
        mutable std::vector<std::uint32_t>                       mExtractCounts;
        mutable std::vector<std::uint8_t>                        mExtractValid;
        mutable std::vector<std::uint32_t> mExtractSourceFrame;

        vk::QueryPool                      mTimestampPool     = nullptr;
        float                              mTimestampPeriodNs = 0.f;
        mutable std::vector<std::uint8_t>  mTimingPending;
        mutable std::vector<std::uint8_t>  mTimingHasCarry;
        mutable std::vector<std::uint32_t> mTimingInstanceCount;
        mutable std::vector<std::uint32_t> mTimingSourceFrame;
    };
} // namespace FREYA_NAMESPACE
