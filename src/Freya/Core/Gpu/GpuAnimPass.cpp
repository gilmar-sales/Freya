#include "Freya/Internal/GpuAnimPassImpl.hpp"
#include "Freya/Math/Math.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

namespace FREYA_NAMESPACE
{
    GpuAnimPass::Impl::Impl(
        const skr::Arc<Device>&              device,
        const skr::Arc<BoneMatrixResources>& boneResources,
        const vk::PipelineLayout pipelineLayout, const vk::Pipeline pipeline,
        const vk::DescriptorSetLayout animSetLayout,
        const vk::DescriptorPool animPool, const vk::DescriptorSet animSet,
        const skr::Arc<GpuAnimCache>& cache,
        const skr::Arc<Buffer>&       instanceBuffer,
        const skr::Arc<Buffer>&       readbackBuffer,
        const skr::Arc<Buffer>&       extractRingBuffer,
        const std::uint32_t           frameCount) :
        mCache(cache), mDevice(device), mBoneResources(boneResources),
        mPipelineLayout(pipelineLayout), mPipeline(pipeline),
        mAnimSetLayout(animSetLayout), mAnimPool(animPool), mAnimSet(animSet),
        mParentsBuffer(cache->parentsBuffer),
        mInvBindBuffer(cache->invBindBuffer),
        mSkeletonHeaderBuffer(cache->skeletonHeaderBuffer),
        mClipHeaderBuffer(cache->clipHeaderBuffer),
        mJointsBuffer(cache->jointsBuffer), mInstanceBuffer(instanceBuffer),
        mInstanceLayout(std::max(1u, frameCount),
                        GpuAnimPass::kMaxInstances * sizeof(GpuAnimInstance),
                        device->GetPhysicalDevice()
                            ->Get()
                            .getProperties()
                            .limits.minStorageBufferOffsetAlignment),
        mBoneMaskBuffer(cache->boneMaskBuffer),
        mRestJointsBuffer(cache->restJointsBuffer),
        mLocalScratchBuffer(cache->localScratchBuffer),
        mGlobalScratchBuffer(cache->globalScratchBuffer),
        mReadbackBuffer(readbackBuffer), mExtractRingBuffer(extractRingBuffer),
        mQuantizedJoints(cache->config.quantized),
        mJointCount(cache->slot0Joints), mFrameCount(std::max(1u, frameCount)),
        mClipCapacity(cache->layout.clipCapacity),
        mSampleCapacity(cache->layout.sampleCapacity),
        mSampleStride(cache->layout.sampleStride), mClips(cache->clips),
        mCounters(cache->counters), mClipCacheLock(cache->clipLock),
        mSkeletonSlots(cache->skeletons),
        mSkeletonTouchClock(cache->skeletonTouchClock),
        mSkeletonCacheLock(cache->skeletonLock)
    {
        mExtractMeta.resize(mFrameCount);
        mExtractCounts.resize(mFrameCount, 0);
        mExtractValid.resize(mFrameCount, 0);
        mExtractSourceFrame.resize(mFrameCount, 0);
        mTimingPending.resize(mFrameCount, 0);
        mTimingHasCarry.resize(mFrameCount, 0);
        mTimingInstanceCount.resize(mFrameCount, 0);
        mTimingSourceFrame.resize(mFrameCount, 0);
        mSlotLeases.resize(mFrameCount);
        {
            const SpinLockGuard guard(mClipCacheLock);
            mLeaseGeneration   = mCache->clipGeneration;
            mStagingGeneration = mCache->clipGeneration;
        }
        createTimestampPool();
    }

    void GpuAnimPass::Impl::createTimestampPool()
    {
        mTimestampPool     = nullptr;
        mTimestampPeriodNs = 0.f;
        if (!mDevice)
            return;

        auto physical = mDevice->GetPhysicalDevice();
        if (!physical)
            return;

        const auto props = physical->Get().getProperties();
        if (props.limits.timestampPeriod <= 0.f)
            return;

        const auto family = mDevice->GetQueueFamilyIndices().graphicsFamily;
        if (!family)
            return;
        const auto qProps = physical->Get().getQueueFamilyProperties();
        if (*family >= qProps.size() || qProps[*family].timestampValidBits == 0)
            return;

        const auto queryCount =
            mFrameCount * GpuAnimPass::kTimestampQueriesPerSlot;
        try
        {
            mTimestampPool = mDevice->Get().createQueryPool(
                vk::QueryPoolCreateInfo()
                    .setQueryType(vk::QueryType::eTimestamp)
                    .setQueryCount(queryCount));
            mTimestampPeriodNs = props.limits.timestampPeriod;
        }
        catch (const vk::SystemError&)
        {
            mTimestampPool     = nullptr;
            mTimestampPeriodNs = 0.f;
        }
    }

    void GpuAnimPass::Impl::writeTimestamp(
        const vk::CommandBuffer commandBuffer, const std::uint32_t queryIndex,
        const vk::PipelineStageFlagBits stage) const
    {
        if (!mTimestampPool)
            return;
        commandBuffer.writeTimestamp(stage, mTimestampPool, queryIndex);
    }

    GpuAnimPass::Impl::~Impl()
    {
        if (!mDevice)
            return;

        mDevice->WaitIdle();
        // Release what this window held so other windows can evict it.
        ReleaseFrameLeases();
        if (mTimestampPool)
        {
            mDevice->Get().destroyQueryPool(mTimestampPool);
            mTimestampPool = nullptr;
        }
        if (mPipeline)
            mDevice->Get().destroyPipeline(mPipeline);
        if (mPipelineLayout)
            mDevice->Get().destroyPipelineLayout(mPipelineLayout);
        if (mAnimPool)
            mDevice->Get().destroyDescriptorPool(mAnimPool);
        if (mAnimSetLayout)
            mDevice->Get().destroyDescriptorSetLayout(mAnimSetLayout);
    }

    void GpuAnimPass::Impl::SetJointExtractList(
        const std::span<const GpuJointExtractRequest> reqs)
    {
        const auto n = std::min(static_cast<std::uint32_t>(reqs.size()),
                                GpuAnimPass::kMaxExtractJoints);
        mExtractRequests.assign(reqs.begin(), reqs.begin() + n);
    }

    bool GpuAnimPass::Impl::PollJointExtract(
        const std::uint32_t                    frameIndex,
        const std::span<GpuJointExtractSample> out,
        std::uint32_t*                         outCount) const
    {
        if (outCount)
            *outCount = 0;
        if (!mExtractRingBuffer || mFrameCount == 0 || out.empty())
            return false;

        // Previous finished frame in the FiF ring (N+1 when polled at Update
        // start before this slot is overwritten by Dispatch).
        const auto prev =
            (extractSlot(frameIndex) + mFrameCount - 1u) % mFrameCount;
        if (!mExtractValid[prev] || mExtractCounts[prev] == 0)
            return false;

        const auto n = std::min(
            { mExtractCounts[prev], static_cast<std::uint32_t>(out.size()),
              static_cast<std::uint32_t>(mExtractMeta[prev].size()) });
        if (n == 0)
            return false;

        const void* mapped = mExtractRingBuffer->GetMapped();
        if (!mapped)
            return false;

        const auto* mats = reinterpret_cast<const Mat4*>(
            static_cast<const std::uint8_t*>(mapped) +
            static_cast<std::size_t>(prev) * extractSlotBytes());

        for (std::uint32_t i = 0; i < n; ++i)
        {
            out[i].boneOffset  = mExtractMeta[prev][i].boneOffset;
            out[i].jointIndex  = mExtractMeta[prev][i].jointIndex;
            out[i].sourceFrame = mExtractSourceFrame[prev];
            out[i]._pad        = 0;
            out[i].skinMatrix  = mats[i];
        }
        if (outCount)
            *outCount = n;
        return true;
    }

    bool GpuAnimPass::Impl::PollTiming(const std::uint32_t  frameIndex,
                                       GpuAnimTimingSample& out) const
    {
        out = {};
        if (!mTimestampPool || mTimestampPeriodNs <= 0.f || mFrameCount == 0)
            return false;

        const auto prev =
            (extractSlot(frameIndex) + mFrameCount - 1u) % mFrameCount;
        if (!mTimingPending[prev])
            return false;

        std::array<std::uint64_t, GpuAnimPass::kTimestampQueriesPerSlot>
                   stamps {};
        const auto first  = prev * GpuAnimPass::kTimestampQueriesPerSlot;
        const auto result = mDevice->Get().getQueryPoolResults(
            mTimestampPool, first, GpuAnimPass::kTimestampQueriesPerSlot,
            sizeof(stamps), stamps.data(), sizeof(std::uint64_t),
            vk::QueryResultFlagBits::e64);
        if (result != vk::Result::eSuccess)
            return false;

        auto deltaMs = [&](const std::uint64_t a, const std::uint64_t b) {
            if (b < a)
                return 0.f;
            return static_cast<float>(b - a) * mTimestampPeriodNs * 1.0e-6f;
        };

        out.valid         = true;
        out.hasCarry      = mTimingHasCarry[prev] != 0;
        out.carryMs       = out.hasCarry ? deltaMs(stamps[0], stamps[1]) : 0.f;
        out.bakeMs        = deltaMs(stamps[2], stamps[3]);
        out.instanceCount = mTimingInstanceCount[prev];
        out.sourceFrame   = mTimingSourceFrame[prev];
        return true;
    }

    void GpuAnimPass::Impl::SetRigIndices(
        const std::uint32_t lookJoint, const std::uint32_t ikRoot,
        const std::uint32_t ikMid, const std::uint32_t ikTip,
        const std::uint32_t rootJoint, const Vec3 lookLocalForward,
        const float lookMaxYawRad, const float lookMaxPitchRad)
    {
        mLookJoint        = lookJoint;
        mIkRoot           = ikRoot;
        mIkMid            = ikMid;
        mIkTip            = ikTip;
        mRootJoint        = rootJoint;
        mLookLocalForward = lookLocalForward;
        mLookMaxYawRad    = lookMaxYawRad;
        mLookMaxPitchRad  = lookMaxPitchRad;

        // Back-compat: CancelRootXZ for single-rig slot 0.
        const SpinLockGuard guard(mSkeletonCacheLock);
        if (mSkeletonSlots[0].resident)
        {
            mDevice->WaitIdle();
            mSkeletonSlots[0].rootJoint = rootJoint;
            WriteSkeletonHeaderUnlocked(0, mSkeletonSlots[0].joints, rootJoint);
        }
    }

    void GpuAnimPass::Impl::WriteSkeletonHeaderUnlocked(
        const std::uint32_t slot, const std::uint32_t jointCount,
        const std::uint32_t rootJoint)
    {
        if (!mSkeletonHeaderBuffer || slot >= SkeletonCapacity())
            return;
        GpuSkeletonHeader h {};
        h.jointCount = jointCount;
        h.rootJoint  = rootJoint;
        mSkeletonHeaderBuffer->Copy(
            &h, sizeof(GpuSkeletonHeader),
            static_cast<std::uint64_t>(slot) * sizeof(GpuSkeletonHeader));
    }

    void GpuAnimPass::Impl::UploadSkeleton(const GpuSkeletonPack& skeleton)
    {
        assert(!StagingOpen() && "UploadSkeleton during instance staging");
        if (StagingOpen())
            return;

        const SpinLockGuard guard(mSkeletonCacheLock);
        // Slot 0 pinned anonymous key — single-rig UploadSkeleton path.
        constexpr std::uint64_t kSlot0Key = 1ull;
        if (!UploadSkeletonSlotUnlocked(0, kSlot0Key, skeleton, mRootJoint))
            return;
        mSkeletonSlots[0].pinned = true;
        mJointCount              = mSkeletonSlots[0].joints;
    }

    void GpuAnimPass::Impl::TouchSkeletonSlotUnlocked(const std::uint32_t slot)
    {
        if (slot >= SkeletonCapacity() || !mSkeletonSlots[slot].resident)
            return;
        mSkeletonSlots[slot].lastTouch = ++mSkeletonTouchClock;
    }

    void GpuAnimPass::Impl::EvictSkeletonSlotUnlocked(const std::uint32_t slot)
    {
        if (slot >= SkeletonCapacity())
            return;
        // Closed CPU staging does not retire reads in earlier GPU frames.
        mDevice->WaitIdle();
        mSkeletonSlots[slot] = {};
        WriteSkeletonHeaderUnlocked(slot, 0, 0xffffffffu);
        if (slot == 0)
            mJointCount = 0;
    }

    bool GpuAnimPass::Impl::UploadSkeletonSlotUnlocked(
        const std::uint32_t slot, const std::uint64_t key,
        const GpuSkeletonPack& skeleton, const std::uint32_t rootJoint)
    {
        if (slot >= SkeletonCapacity() || key == 0 || !mParentsBuffer ||
            !mInvBindBuffer)
            return false;

        const auto jc = std::min(skeleton.jointCount, GpuAnimPass::kMaxJoints);
        if (jc == 0)
            return false;
        if (mSkeletonSlots[slot].resident)
            mDevice->WaitIdle();

        const auto skelBase = slot * GpuAnimPass::kMaxJoints;
        const auto resolvedRoot =
            rootJoint != 0xffffffffu ? rootJoint : mRootJoint;

        std::vector<std::int32_t> parents(GpuAnimPass::kMaxJoints, -1);
        for (std::uint32_t i = 0; i < jc; ++i)
        {
            if (i < skeleton.parents.size())
                parents[i] = skeleton.parents[i];
        }
        mParentsBuffer->Copy(
            parents.data(),
            static_cast<std::uint32_t>(parents.size() * sizeof(std::int32_t)),
            static_cast<std::uint64_t>(skelBase) * sizeof(std::int32_t));

        std::vector<Mat4> inv(GpuAnimPass::kMaxJoints, Mat4(1.f));
        for (std::uint32_t i = 0; i < jc; ++i)
        {
            if (i < skeleton.inverseBind.size())
                inv[i] = skeleton.inverseBind[i];
        }
        mInvBindBuffer->Copy(
            inv.data(), static_cast<std::uint32_t>(inv.size() * sizeof(Mat4)),
            static_cast<std::uint64_t>(skelBase) * sizeof(Mat4));

        WriteSkeletonHeaderUnlocked(slot, jc, resolvedRoot);

        auto& meta     = mSkeletonSlots[slot];
        meta.key       = key;
        meta.resident  = true;
        meta.pinned    = false;
        meta.joints    = jc;
        meta.rootJoint = resolvedRoot;
        meta.lastTouch = ++mSkeletonTouchClock;
        return true;
    }

    std::uint32_t GpuAnimPass::Impl::FindSkeletonSlotUnlocked(
        const std::uint64_t key) const
    {
        if (key == 0)
            return 0xffffffffu;
        for (std::uint32_t i = 0; i < SkeletonCapacity(); ++i)
        {
            if (mSkeletonSlots[i].resident && mSkeletonSlots[i].key == key)
                return i;
        }
        return 0xffffffffu;
    }

    std::uint32_t GpuAnimPass::Impl::FindSkeletonSlot(
        const std::uint64_t key) const
    {
        const SpinLockGuard guard(mSkeletonCacheLock);
        return FindSkeletonSlotUnlocked(key);
    }

    std::uint32_t GpuAnimPass::Impl::EnsureSkeletonResident(
        const std::uint64_t key, const GpuSkeletonPack& skeleton,
        const std::uint32_t rootJoint)
    {
        const SpinLockGuard guard(mSkeletonCacheLock);
        const auto          hit = FindSkeletonSlotUnlocked(key);
        if (hit != 0xffffffffu)
        {
            TouchSkeletonSlotUnlocked(hit);
            return hit;
        }

        std::uint32_t freeSlot = 0xffffffffu;
        for (std::uint32_t i = 0; i < SkeletonCapacity(); ++i)
        {
            if (!mSkeletonSlots[i].resident)
            {
                freeSlot = i;
                break;
            }
        }

        if (freeSlot == 0xffffffffu)
        {
            if (StagingOpen())
                return 0xffffffffu;

            std::uint64_t oldest = ~0ull;
            for (std::uint32_t i = 0; i < SkeletonCapacity(); ++i)
            {
                const auto& s = mSkeletonSlots[i];
                if (!s.resident || s.pinned)
                    continue;
                if (s.lastTouch < oldest)
                {
                    oldest   = s.lastTouch;
                    freeSlot = i;
                }
            }
            if (freeSlot == 0xffffffffu)
                return 0xffffffffu;
            EvictSkeletonSlotUnlocked(freeSlot);
        }

        if (!UploadSkeletonSlotUnlocked(freeSlot, key, skeleton, rootJoint))
            return 0xffffffffu;
        if (freeSlot == 0)
            mJointCount = mSkeletonSlots[0].joints;
        return freeSlot;
    }

    void GpuAnimPass::Impl::PinSkeletonSlot(const std::uint32_t slot,
                                            const bool          pinned)
    {
        const SpinLockGuard guard(mSkeletonCacheLock);
        if (slot >= SkeletonCapacity() || !mSkeletonSlots[slot].resident)
            return;
        mSkeletonSlots[slot].pinned = pinned;
    }

    std::uint32_t GpuAnimPass::Impl::ResidentSkeletonCount() const
    {
        const SpinLockGuard guard(mSkeletonCacheLock);
        std::uint32_t       n = 0;
        for (const auto& s : mSkeletonSlots)
            if (s.resident)
                ++n;
        return n;
    }

    void GpuAnimPass::Impl::CaptureDebugSnapshot(
        GpuAnimDebugSnapshot& out) const
    {
        const SpinLockGuard clipGuard(mClipCacheLock);
        const SpinLockGuard skelGuard(mSkeletonCacheLock);
        out                         = {};
        out.enabled                 = mEnabled;
        out.quantizedJoints         = mQuantizedJoints;
        out.timestampQueriesEnabled = HasTimestampQueries();
        out.instanceCount           = mInstanceCount;
        out.skeletonJoints          = mJointCount;
        out.maxClips                = mClipCapacity;
        out.maxSkeletons            = SkeletonCapacity();
        out.maxBakedJoints          = mSampleCapacity;
        out.jointsPerClipSlot       = JointsPerClipSlot();
        out.residentClips           = mClips.ResidentCount();
        std::uint32_t skelResident  = 0;
        for (const auto& s : mSkeletonSlots)
            if (s.resident)
                ++skelResident;
        out.residentSkeletons = skelResident;
        out.extractRequests =
            static_cast<std::uint32_t>(mExtractRequests.size());

        out.sampleCapacity = mSampleCapacity;
        out.sampleUsed     = static_cast<std::uint32_t>(mClips.UsedSamples());
        out.sampleFree     = static_cast<std::uint32_t>(mClips.FreeSamples());
        out.largestFreeRun = mClips.LargestFreeRun();
        out.freeRuns       = mClips.FreeRunCount();

        out.slots.resize(mClipCapacity);
        std::uint32_t leased = 0;
        for (std::uint32_t i = 0; i < mClipCapacity; ++i)
        {
            const auto& e = mClips.Get(i);
            out.slots[i]  = {
                i,           e.key,        e.resident,   e.pinned,
                e.lastTouch, e.frameCount, e.jointCount, e.sampleBase,
                e.leases
            };
            if (e.resident && e.leases > 0)
                ++leased;
        }
        out.leasedClips = leased;
        out.cache       = mCounters;

        out.skeletons.resize(SkeletonCapacity());
        for (std::uint32_t i = 0; i < SkeletonCapacity(); ++i)
        {
            const auto& s    = mSkeletonSlots[i];
            out.skeletons[i] = { i,           s.key,    s.resident, s.pinned,
                                 s.lastTouch, s.joints, s.rootJoint };
        }
    }

    std::uint32_t GpuAnimPass::Impl::JointsPerClipSlot() const
    {
        return mClipCapacity == 0 ? 0u : mSampleCapacity / mClipCapacity;
    }

    std::uint32_t GpuAnimPass::Impl::ResidentClipCount() const
    {
        const SpinLockGuard guard(mClipCacheLock);
        return mClips.ResidentCount();
    }

    void GpuAnimPass::Impl::DropStaleLeasesUnlocked() const
    {
        // A reset (possibly by another window) already cleared the counts.
        // Unleasing now would release somebody else's lease.
        if (mLeaseGeneration == mCache->clipGeneration)
            return;
        mPendingLeases.clear();
        for (auto& leases : mSlotLeases)
            leases.clear();
        mLeaseGeneration = mCache->clipGeneration;
    }

    void GpuAnimPass::Impl::ReleasePendingLeasesUnlocked() const
    {
        DropStaleLeasesUnlocked();
        for (const auto h : mPendingLeases)
            mClips.Unlease(h);
        mPendingLeases.clear();
    }

    void GpuAnimPass::Impl::ReleaseSlotLeasesUnlocked(
        const std::uint32_t slot) const
    {
        DropStaleLeasesUnlocked();
        if (slot >= mSlotLeases.size())
            return;
        for (const auto h : mSlotLeases[slot])
            mClips.Unlease(h);
        mSlotLeases[slot].clear();
    }

    void GpuAnimPass::Impl::CountRejectUnlocked(
        const GpuClipOutcome outcome) const
    {
        switch (outcome)
        {
            case GpuClipOutcome::ExceedsBudget:
                ++mCounters.rejectedTooLarge;
                break;
            case GpuClipOutcome::NoHeaderSlot:
                ++mCounters.rejectedNoHeader;
                break;
            case GpuClipOutcome::Busy:
                ++mCounters.rejectedBusy;
                break;
            case GpuClipOutcome::Pinned:
                ++mCounters.rejectedPinned;
                break;
            case GpuClipOutcome::Fragmented:
                ++mCounters.rejectedFragmented;
                break;
            case GpuClipOutcome::NoSpace:
                ++mCounters.rejectedNoSpace;
                break;
            case GpuClipOutcome::EvictionClosed:
                ++mCounters.rejectedEvictionClosed;
                break;
            case GpuClipOutcome::Hit:
            case GpuClipOutcome::Placed:
                break;
            default:
                ++mCounters.rejectedInvalid;
                break;
        }
    }

    void GpuAnimPass::Impl::ResetClipCacheUnlocked()
    {
        // Explicit global barrier: the one remaining full-device wait on the
        // clip path. Substitution and eviction rely on frame leases instead.
        mDevice->WaitIdle();
        ReleasePendingLeasesUnlocked();
        for (auto& leases : mSlotLeases)
            leases.clear();
        mClips.Clear();
        ++mCache->clipGeneration;
        mLeaseGeneration = mCache->clipGeneration;
        // This window's staged indices keep their old meaning (null or new
        // header contents); other windows null theirs before dispatching.
        mStagingGeneration = mCache->clipGeneration;
        if (!mClipHeaderBuffer)
            return;
        // Capacity headers plus the null header, all zeroed.
        std::vector<GpuClipHeader> empty(mClipCapacity + 1u);
        mClipHeaderBuffer->Copy(
            empty.data(),
            static_cast<std::uint32_t>(empty.size() * sizeof(GpuClipHeader)));
    }

    void GpuAnimPass::Impl::ResetClipCache()
    {
        const SpinLockGuard guard(mClipCacheLock);
        assert(!StagingOpen() && "ResetClipCache during instance staging");
        if (StagingOpen())
            return;
        ResetClipCacheUnlocked();
    }

    void GpuAnimPass::Impl::TouchClipSlot(const std::uint32_t slot)
    {
        const SpinLockGuard guard(mClipCacheLock);
        mClips.Touch(slot);
    }

    void GpuAnimPass::Impl::PinClipSlot(const std::uint32_t slot,
                                        const bool          pinned)
    {
        const SpinLockGuard guard(mClipCacheLock);
        mClips.SetPinned(slot, pinned);
    }

    std::uint32_t GpuAnimPass::Impl::FindClipSlot(const std::uint64_t key) const
    {
        const SpinLockGuard guard(mClipCacheLock);
        return mClips.Find(key);
    }

    void GpuAnimPass::Impl::ClearHeaderUnlocked(const std::uint32_t header)
    {
        if (!mClipHeaderBuffer || header >= mClipCapacity)
            return;
        const GpuClipHeader empty {};
        mClipHeaderBuffer->Copy(
            &empty, sizeof(GpuClipHeader),
            static_cast<std::uint64_t>(header) * sizeof(GpuClipHeader));
    }

    void GpuAnimPass::Impl::WriteHeaderUnlocked(const std::uint32_t  header,
                                                const GpuClipHeader& h)
    {
        if (!mClipHeaderBuffer || header > mClipCapacity)
            return;
        mClipHeaderBuffer->Copy(
            &h, sizeof(GpuClipHeader),
            static_cast<std::uint64_t>(header) * sizeof(GpuClipHeader));
    }

    GpuAnimPass::Impl::PackedClip GpuAnimPass::Impl::PackForPool(
        const BakedClip& clip) const
    {
        PackedClip packed;
        if (mQuantizedJoints)
            packed.quants = PackClipJointsQuant(clip);
        else
            packed.floats = PackClipJointsFloat(clip);
        return packed;
    }

    std::uint64_t GpuAnimPass::Impl::PackedBytes(const PackedClip& p) const
    {
        const auto count = mQuantizedJoints ? p.quants.size() : p.floats.size();
        return static_cast<std::uint64_t>(count) * mSampleStride;
    }

    void GpuAnimPass::Impl::WriteSamplesUnlocked(const PackedClip&   packed,
                                                 const std::uint32_t sampleBase)
    {
        if (!mJointsBuffer)
            return;
        const auto offset =
            static_cast<std::uint64_t>(sampleBase) * mSampleStride;
        if (mQuantizedJoints)
            mJointsBuffer->Copy(packed.quants.data(), PackedBytes(packed),
                                offset);
        else
            mJointsBuffer->Copy(packed.floats.data(), PackedBytes(packed),
                                offset);
    }

    GpuClipResult GpuAnimPass::Impl::TryEnsureClipResident(
        const std::uint64_t key, const BakedClip& clip)
    {
        ClipResidencyTable::Request request {};
        request.key               = key;
        request.frameCount        = clip.frameCount;
        request.jointCount        = clip.jointCount;
        request.sourceSampleCount = clip.joints.size();

        {
            const SpinLockGuard guard(mClipCacheLock);
            if (const auto hit = mClips.Find(key); hit != 0xffffffffu)
            {
                mClips.Touch(hit);
                ++mCounters.hits;
                return { GpuClipOutcome::Hit, hit };
            }
            std::uint32_t count = 0;
            const auto    v     = ClipResidencyTable::ValidateShape(
                request, mSampleCapacity, count);
            if (v != GpuClipOutcome::Placed)
            {
                CountRejectUnlocked(v);
                return { v, 0xffffffffu };
            }
        }

        // Packing is the expensive part: keep it outside the spinlock.
        const auto packed = PackForPool(clip);

        const SpinLockGuard guard(mClipCacheLock);
        // Another worker may have loaded the same key while we packed.
        if (const auto hit = mClips.Find(key); hit != 0xffffffffu)
        {
            mClips.Touch(hit);
            ++mCounters.hits;
            return { GpuClipOutcome::Hit, hit };
        }

        std::vector<std::uint32_t> evicted;
        // Concurrent packing never evicts: another worker may hold an index.
        const auto placement = mClips.Ensure(request, !StagingOpen(), &evicted);
        if (!placement.IsOk())
        {
            CountRejectUnlocked(placement.outcome);
            return { placement.outcome, 0xffffffffu };
        }

        for (const auto h : evicted)
        {
            ClearHeaderUnlocked(h);
            ++mCounters.evictions;
        }
        // Samples are written before the header publishes their base.
        WriteSamplesUnlocked(packed, placement.sampleBase);
        WriteHeaderUnlocked(placement.header,
                            MakeGpuClipHeader(clip, placement.sampleBase));
        ++mCounters.misses;
        mCounters.uploadedBytes += PackedBytes(packed) + sizeof(GpuClipHeader);
        return { GpuClipOutcome::Placed, placement.header };
    }

    std::uint32_t GpuAnimPass::Impl::EnsureClipResident(const std::uint64_t key,
                                                        const BakedClip& clip)
    {
        const auto r = TryEnsureClipResident(key, clip);
        return r.IsOk() ? r.slot : 0xffffffffu;
    }

    bool GpuAnimPass::Impl::UploadClipSlot(const std::uint32_t slot,
                                           const std::uint64_t key,
                                           const BakedClip&    clip)
    {
        // Direct slot writes stay main-only; workers use EnsureClipResident.
        assert(!StagingOpen() && "UploadClipSlot during instance staging");
        if (StagingOpen() || slot >= mClipCapacity)
            return false;

        ClipResidencyTable::Request request {};
        request.key               = key;
        request.frameCount        = clip.frameCount;
        request.jointCount        = clip.jointCount;
        request.sourceSampleCount = clip.joints.size();
        std::uint32_t count       = 0;
        if (const auto v = ClipResidencyTable::ValidateShape(
                request, mSampleCapacity, count);
            v != GpuClipOutcome::Placed)
        {
            const SpinLockGuard guard(mClipCacheLock);
            CountRejectUnlocked(v);
            return false;
        }

        const auto packed = PackForPool(clip);

        const SpinLockGuard guard(mClipCacheLock);
        const auto          placement = mClips.Place(slot, request);
        if (!placement.IsOk())
        {
            CountRejectUnlocked(placement.outcome);
            return false;
        }
        WriteSamplesUnlocked(packed, placement.sampleBase);
        WriteHeaderUnlocked(slot,
                            MakeGpuClipHeader(clip, placement.sampleBase));
        mCounters.uploadedBytes += PackedBytes(packed) + sizeof(GpuClipHeader);
        return true;
    }

    void GpuAnimPass::Impl::EvictClipSlot(const std::uint32_t slot)
    {
        const SpinLockGuard guard(mClipCacheLock);
        assert(!StagingOpen() && "EvictClipSlot during instance staging");
        if (StagingOpen())
            return;
        // Leased clips are refused: no full-device wait.
        if (mClips.Remove(slot))
            ClearHeaderUnlocked(slot);
    }

    GpuBakeUploadResult GpuAnimPass::Impl::UploadBakesChecked(
        const GpuBakePack& pack)
    {
        GpuBakeUploadResult result {};
        // Caller holds mClipCacheLock (or is about to take it) as noted.
        const auto reject =
            [&](GpuBakeUploadStatus status, const std::uint32_t clip) {
                result            = {};
                result.status     = status;
                result.failedClip = clip;
                return result;
            };
        // For rejections before the commit, which runs without the lock.
        const auto rejectCounted =
            [&](GpuBakeUploadStatus status, const std::uint32_t clip) {
                const SpinLockGuard guard(mClipCacheLock);
                ++mCounters.batchRejected;
                return reject(status, clip);
            };
        if (StagingOpen())
            return rejectCounted(GpuBakeUploadStatus::Staging, 0);
        if (pack.quantized != mQuantizedJoints)
            return rejectCounted(GpuBakeUploadStatus::FormatMismatch, 0);
        if (pack.headers.size() > mClipCapacity)
            return rejectCounted(GpuBakeUploadStatus::TooManyClips, 0);

        const auto poolCount = static_cast<std::uint64_t>(
            mQuantizedJoints ? pack.quantJoints.size()
                             : pack.floatJoints.size());

        // Validate every clip before the cache is touched.
        std::uint64_t total = 0;
        for (std::uint32_t i = 0; i < pack.headers.size(); ++i)
        {
            const auto&                 h = pack.headers[i];
            ClipResidencyTable::Request request {};
            request.key        = GpuClipKey(std::to_string(i));
            request.frameCount = h.frameCount;
            request.jointCount = h.jointCount;
            request.sourceSampleCount =
                static_cast<std::uint64_t>(h.frameCount) * h.jointCount;
            std::uint32_t count = 0;
            switch (ClipResidencyTable::ValidateShape(
                request, mSampleCapacity, count))
            {
                case GpuClipOutcome::Placed:
                    break;
                case GpuClipOutcome::ExceedsBudget:
                    return rejectCounted(GpuBakeUploadStatus::SampleBudget, i);
                default:
                    return rejectCounted(GpuBakeUploadStatus::InvalidClip, i);
            }
            if (static_cast<std::uint64_t>(h.jointsBase) + count > poolCount)
                return rejectCounted(GpuBakeUploadStatus::SourceRange, i);
            total += count;
            if (total > mSampleCapacity)
                return rejectCounted(GpuBakeUploadStatus::SampleBudget, i);
        }

        // Commit: replace the cache. Clip i lives in header i, pinned.
        const SpinLockGuard guard(mClipCacheLock);
        ResetClipCacheUnlocked();
        for (std::uint32_t i = 0; i < pack.headers.size(); ++i)
        {
            const auto&                 h = pack.headers[i];
            ClipResidencyTable::Request request {};
            request.key        = GpuClipKey(std::to_string(i));
            request.frameCount = h.frameCount;
            request.jointCount = h.jointCount;
            request.sourceSampleCount =
                static_cast<std::uint64_t>(h.frameCount) * h.jointCount;
            const auto placement = mClips.Place(i, request);
            if (!placement.IsOk())
            {
                ++mCounters.batchRejected;
                return reject(GpuBakeUploadStatus::SampleBudget, i);
            }

            const auto count = placement.sampleCount;
            const auto bytes =
                static_cast<std::uint64_t>(count) * mSampleStride;
            const auto dst = static_cast<std::uint64_t>(placement.sampleBase) *
                             mSampleStride;
            if (mQuantizedJoints)
                mJointsBuffer->Copy(pack.quantJoints.data() + h.jointsBase,
                                    bytes, dst);
            else
                mJointsBuffer->Copy(pack.floatJoints.data() + h.jointsBase,
                                    bytes, dst);

            GpuClipHeader header = h;
            header.jointsBase    = placement.sampleBase;
            WriteHeaderUnlocked(i, header);
            mClips.SetPinned(i, true);
            mCounters.uploadedBytes += bytes + sizeof(GpuClipHeader);
            result.samples += count;
            ++result.clips;
        }
        result.status = GpuBakeUploadStatus::Ok;
        return result;
    }

    void GpuAnimPass::Impl::UploadBakes(const GpuBakePack& pack)
    {
        assert(!StagingOpen() && "UploadBakes during instance staging");
        const auto r = UploadBakesChecked(pack);
        if (!r.IsOk())
            std::cerr << "GpuAnimPass: UploadBakes rejected (status "
                      << static_cast<int>(r.status) << ", clip " << r.failedClip
                      << "); previous cache kept\n";
    }

    void GpuAnimPass::Impl::UploadBoneMask(const std::span<const float> weights)
    {
        if (!mBoneMaskBuffer || weights.empty())
            return;
        mDevice->WaitIdle();
        const auto n = std::min(static_cast<std::uint32_t>(weights.size()),
                                GpuAnimPass::kMaxJoints * SkeletonCapacity());
        mBoneMaskBuffer->Copy(weights.data(),
                              static_cast<std::uint32_t>(n * sizeof(float)));
    }

    void GpuAnimPass::Impl::UploadRestJoints(
        const std::span<const GpuFloatJoint> joints)
    {
        UploadRestJoints(0, joints);
    }

    void GpuAnimPass::Impl::UploadRestJoints(
        const std::span<const GpuQuantJoint> joints)
    {
        UploadRestJoints(0, joints);
    }

    void GpuAnimPass::Impl::UploadRestJoints(
        const std::uint32_t                  skeletonSlot,
        const std::span<const GpuFloatJoint> joints)
    {
        if (mQuantizedJoints || !mRestJointsBuffer || joints.empty() ||
            skeletonSlot >= SkeletonCapacity())
            return;
        mDevice->WaitIdle();
        const auto n = std::min(
            static_cast<std::uint32_t>(joints.size()), GpuAnimPass::kMaxJoints);
        const auto skelBase = skeletonSlot * GpuAnimPass::kMaxJoints;
        mRestJointsBuffer->Copy(
            joints.data(),
            static_cast<std::uint32_t>(n * sizeof(GpuFloatJoint)),
            static_cast<std::uint64_t>(skelBase) * sizeof(GpuFloatJoint));
    }

    void GpuAnimPass::Impl::UploadRestJoints(
        const std::uint32_t                  skeletonSlot,
        const std::span<const GpuQuantJoint> joints)
    {
        if (!mQuantizedJoints || !mRestJointsBuffer || joints.empty() ||
            skeletonSlot >= SkeletonCapacity())
            return;
        mDevice->WaitIdle();
        const auto n = std::min(
            static_cast<std::uint32_t>(joints.size()), GpuAnimPass::kMaxJoints);
        const auto skelBase = skeletonSlot * GpuAnimPass::kMaxJoints;
        mRestJointsBuffer->Copy(
            joints.data(),
            static_cast<std::uint32_t>(n * sizeof(GpuQuantJoint)),
            static_cast<std::uint64_t>(skelBase) * sizeof(GpuQuantJoint));
    }

    void GpuAnimPass::Impl::BeginInstanceUploads()
    {
        if (!mInstanceStagingOpen)
            ++mCache->openStaging;
        mInstanceStagingOpen = true;
        mInstanceUploads.Begin();
    }

    void GpuAnimPass::Impl::ReserveInstanceUploads(const std::uint32_t count)
    {
        mInstanceUploads.Reserve(count);
    }

    void GpuAnimPass::Impl::UploadInstanceUploads(
        const std::span<const GpuAnimInstance> instances)
    {
        mInstanceUploads.Upload(instances);
    }

    namespace
    {
        /// Clip-index channels read by the bake shader, with the weight gates
        /// the shader applies (see skin_bake_body.inc).
        constexpr std::size_t kClipChannels = 5;

        struct ClipChannel
        {
            std::uint32_t index  = 0xffffffffu;
            bool          active = false;
        };

        std::array<ClipChannel, kClipChannels> ClipChannelsOf(
            const GpuAnimInstance& inst)
        {
            const auto flags = static_cast<std::uint32_t>(inst.flags);
            return { ClipChannel { inst.clipA, true },
                     ClipChannel { inst.clipB, inst.wB > 0.f },
                     ClipChannel { inst.clipC, inst.wC > 0.f },
                     ClipChannel { inst.clipMask, (flags & 2u) != 0u &&
                                                      inst.weightMask > 0.f },
                     ClipChannel { inst.clipAdd, (flags & 4u) != 0u &&
                                                     inst.weightAdd > 0.f } };
        }

        void SetClipChannelIndex(GpuAnimInstance& inst, const std::size_t c,
                                 const std::uint32_t value)
        {
            switch (c)
            {
                case 0:
                    inst.clipA = value;
                    break;
                case 1:
                    inst.clipB = value;
                    break;
                case 2:
                    inst.clipC = value;
                    break;
                case 3:
                    inst.clipMask = value;
                    break;
                default:
                    inst.clipAdd = value;
                    break;
            }
        }
    } // namespace

    void GpuAnimPass::Impl::SanitizeStagingUnlocked(const bool allClips) const
    {
        const auto nullHeader = mClipCapacity;
        const auto isValid    = [&](const std::uint32_t h) {
            return !allClips && h < mClipCapacity && mClips.Get(h).resident;
        };

        bool rewrite = false;
        for (std::uint32_t i = 0; i < mInstanceCount && !rewrite; ++i)
        {
            for (const auto& ch : ClipChannelsOf(mInstanceStaging[i]))
                rewrite =
                    rewrite || (ch.index != nullHeader && !isValid(ch.index));
        }
        if (!rewrite)
            return;

        // The span may already point into mSanitizedInstances: copy first.
        std::vector<GpuAnimInstance> copy(
            mInstanceStaging.begin(),
            mInstanceStaging.begin() + mInstanceCount);
        for (auto& inst : copy)
        {
            const auto channels = ClipChannelsOf(inst);
            for (std::size_t c = 0; c < kClipChannels; ++c)
                if (!isValid(channels[c].index))
                    SetClipChannelIndex(inst, c, nullHeader);
        }
        mSanitizedInstances = std::move(copy);
        mInstanceStaging    = std::span<const GpuAnimInstance>(
            mSanitizedInstances.data(), mSanitizedInstances.size());
    }

    void GpuAnimPass::Impl::EndInstanceUploads()
    {
        if (mInstanceStagingOpen)
            --mCache->openStaging;
        mInstanceStagingOpen = false;

        mInstanceStaging = mInstanceUploads.End();
        mInstanceCount   = static_cast<std::uint32_t>(mInstanceStaging.size());
        mInstanceCount   = std::min(mInstanceCount, GpuAnimPass::kMaxInstances);

        // Clip indices are checked against the table. A channel that is not a
        // resident header reads the null header (identity pose). Resident
        // clips referenced by active channels are leased until the frame
        // slot that dispatches them retires.
        const SpinLockGuard guard(mClipCacheLock);
        ReleasePendingLeasesUnlocked();

        SanitizeStagingUnlocked(false);
        mStagingGeneration = mCache->clipGeneration;

        const auto isResident = [&](const std::uint32_t h) {
            return h < mClipCapacity && mClips.Get(h).resident;
        };

        for (std::uint32_t i = 0; i < mInstanceCount; ++i)
        {
            for (const auto& ch : ClipChannelsOf(mInstanceStaging[i]))
                if (ch.active && isResident(ch.index))
                    mPendingLeases.push_back(ch.index);
        }
        std::sort(mPendingLeases.begin(), mPendingLeases.end());
        mPendingLeases.erase(
            std::unique(mPendingLeases.begin(), mPendingLeases.end()),
            mPendingLeases.end());
        for (const auto h : mPendingLeases)
            mClips.Lease(h);

        if (mInstanceCount == 0)
            return;

        // Sticky GPU-owned palette spans for FiF carry (sparse LOD). CPU
        // UploadBoneMatrices unmarks its own span so mixed mode is safe.
        if (mBoneResources)
        {
            for (std::uint32_t i = 0; i < mInstanceCount; ++i)
            {
                const auto& inst = mInstanceStaging[i];
                const auto  jc =
                    std::min(inst.jointCount, GpuAnimPass::kMaxJoints);
                if (jc == 0)
                    continue;
                mBoneResources->MarkGpuOwnedBones(inst.boneOffset, jc);
            }
        }
    }

    void GpuAnimPass::Impl::UploadInstances(
        const std::span<const GpuAnimInstance> instances)
    {
        BeginInstanceUploads();
        ReserveInstanceUploads(static_cast<std::uint32_t>(instances.size()));
        UploadInstanceUploads(instances);
        EndInstanceUploads();
    }

    void GpuAnimPass::Impl::Dispatch(const skr::Arc<CommandPool>& commandPool,
                                     const std::uint32_t frameIndex) const
    {
        if (!mEnabled || mInstanceCount == 0 || !mBoneResources || !mPipeline)
            return;

        auto       commandBuffer = commandPool->GetCommandBuffer();
        const auto slot          = extractSlot(frameIndex);
        const auto qBase         = timestampQueryBase(frameIndex);

        // The clips this dispatch reads stay resident until RetireFrameSlot
        // runs for this flight slot, after its fence has signalled.
        {
            const SpinLockGuard guard(mClipCacheLock);
            ReleaseSlotLeasesUnlocked(slot);
            // Another window reset the cache after these were staged: their
            // header indices may now name unrelated clips.
            if (mStagingGeneration != mCache->clipGeneration)
            {
                SanitizeStagingUnlocked(true);
                mStagingGeneration = mCache->clipGeneration;
            }
            mSlotLeases[slot] = mPendingLeases;
            for (const auto h : mSlotLeases[slot])
                mClips.Lease(h);
        }

        if (mTimestampPool)
        {
            commandBuffer.resetQueryPool(
                mTimestampPool, qBase, GpuAnimPass::kTimestampQueriesPerSlot);
            mTimingPending[slot]       = 1;
            mTimingHasCarry[slot]      = mCopyPrevBones ? 1 : 0;
            mTimingInstanceCount[slot] = mInstanceCount;
            mTimingSourceFrame[slot]   = frameIndex;
        }

        if (mCopyPrevBones)
        {
            writeTimestamp(commandBuffer, qBase + 0,
                           vk::PipelineStageFlagBits::eTopOfPipe);
            // Sparse LOD: seed GPU-owned spans from the previous FiF slot so
            // instances omitted this frame keep a continuous pose. CPU Upload
            // spans stay untouched (see BoneMatrixResources::mGpuOwned).
            mBoneResources->RecordCarryBonesFromPreviousFrame(
                commandBuffer, frameIndex);
            mBoneResources->RecordCopyCurrentToPrev(commandBuffer, frameIndex);
            writeTimestamp(commandBuffer, qBase + 1,
                           vk::PipelineStageFlagBits::eTransfer);
        }
        else if (mTimestampPool)
        {
            // Keep query indices stable when carry is disabled.
            writeTimestamp(commandBuffer, qBase + 0,
                           vk::PipelineStageFlagBits::eTopOfPipe);
            writeTimestamp(commandBuffer, qBase + 1,
                           vk::PipelineStageFlagBits::eTopOfPipe);
        }

        writeTimestamp(commandBuffer, qBase + 2,
                       vk::PipelineStageFlagBits::eComputeShader);
        recordCompute(commandBuffer, frameIndex);
        writeTimestamp(commandBuffer, qBase + 3,
                       vk::PipelineStageFlagBits::eComputeShader);
        recordJointExtract(commandBuffer, frameIndex);
    }

    void GpuAnimPass::Impl::RetireFrameSlot(
        const std::uint32_t frameIndex) const
    {
        const SpinLockGuard guard(mClipCacheLock);
        ReleaseSlotLeasesUnlocked(extractSlot(frameIndex));
    }

    void GpuAnimPass::Impl::ReleaseFrameLeases()
    {
        if (mInstanceStagingOpen)
        {
            --mCache->openStaging;
            mInstanceStagingOpen = false;
        }
        const SpinLockGuard guard(mClipCacheLock);
        ReleasePendingLeasesUnlocked();
        for (std::uint32_t i = 0; i < mSlotLeases.size(); ++i)
            ReleaseSlotLeasesUnlocked(i);
    }

    void GpuAnimPass::Impl::DispatchImmediate(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t          frameIndex) const
    {
        if (!mEnabled || mInstanceCount == 0 || !mBoneResources || !mPipeline ||
            !mDevice)
            return;

        mDevice->WaitIdle();
        {
            const SpinLockGuard guard(mClipCacheLock);
            if (mStagingGeneration != mCache->clipGeneration)
            {
                SanitizeStagingUnlocked(true);
                mStagingGeneration = mCache->clipGeneration;
            }
        }

        auto cb = commandPool->CreateCommandBuffer();
        cb.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        recordCompute(cb, frameIndex);
        recordJointExtract(cb, frameIndex);
        cb.end();

        const auto submitInfo =
            vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(&cb);
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(), submitInfo);
        commandPool->FreeCommandBuffer(cb);
    }

    void GpuAnimPass::Impl::recordCompute(const vk::CommandBuffer commandBuffer,
                                          const std::uint32_t frameIndex) const
    {
        // Frame graph callers have waited for this flight slot's fence;
        // DispatchImmediate waits for the entire device before this copy.
        const auto instanceOffset = mInstanceLayout.Offset(frameIndex);
        mInstanceBuffer->Copy(
            mInstanceStaging.data(), mInstanceCount * sizeof(GpuAnimInstance),
            instanceOffset);
        // Scratch is shared across dispatches. Submission order alone does
        // not prevent overlapping compute writes from adjacent frames.
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eComputeShader, {},
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite),
            {}, {});
        commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, mPipeline);
        const auto boneSet = mBoneResources->GetSet(frameIndex);
        const auto sets    = std::array { boneSet, mAnimSet };
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, mPipelineLayout, 0, sets,
            instanceOffset);

        PushConstants pc {};
        pc.instanceCount    = mInstanceCount;
        pc.jointCount       = mJointCount;
        pc.rootJoint        = mRootJoint;
        pc.skeletonCapacity = SkeletonCapacity();
        commandBuffer.pushConstants(
            mPipelineLayout, vk::ShaderStageFlagBits::eCompute, 0,
            sizeof(PushConstants), &pc);

        const auto groups = (mInstanceCount + 63u) / 64u;
        commandBuffer.dispatch(groups, 1, 1);

        const auto bonesOff = mBoneResources->BonesByteOffset(frameIndex);
        const auto bytes    = mBoneResources->PaletteBytes();
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eVertexShader, {}, {},
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setBuffer(mBoneResources->GetBuffer()->Get())
                .setOffset(bonesOff)
                .setSize(bytes),
            {});
    }

    void GpuAnimPass::Impl::recordJointExtract(
        const vk::CommandBuffer commandBuffer,
        const std::uint32_t     frameIndex) const
    {
        if (!mExtractRingBuffer || !mBoneResources || mExtractRequests.empty())
            return;

        const auto slot = extractSlot(frameIndex);
        const auto n =
            std::min(static_cast<std::uint32_t>(mExtractRequests.size()),
                     GpuAnimPass::kMaxExtractJoints);
        if (n == 0)
            return;

        mExtractMeta[slot].assign(
            mExtractRequests.begin(), mExtractRequests.begin() + n);
        mExtractCounts[slot]      = n;
        mExtractSourceFrame[slot] = frameIndex;
        // Valid for Poll only after GPU finishes this FiF slot (next wrap).
        mExtractValid[slot] = 1;

        const auto bonesBase = mBoneResources->BonesByteOffset(frameIndex);
        const auto dstBase =
            static_cast<vk::DeviceSize>(slot) * extractSlotBytes();
        const auto matBytes = static_cast<vk::DeviceSize>(sizeof(Mat4));

        // Compute → transfer; vertex still uses bones via prior barrier.
        std::vector<vk::BufferCopy> regions;
        regions.reserve(n);
        for (std::uint32_t i = 0; i < n; ++i)
        {
            const auto& req = mExtractRequests[i];
            const auto  src =
                bonesBase +
                static_cast<vk::DeviceSize>(req.boneOffset + req.jointIndex) *
                    matBytes;
            regions.push_back(vk::BufferCopy()
                                  .setSrcOffset(src)
                                  .setDstOffset(dstBase + i * matBytes)
                                  .setSize(matBytes));
        }

        const auto rangeBytes = n * matBytes;
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader |
                vk::PipelineStageFlagBits::eVertexShader,
            vk::PipelineStageFlagBits::eTransfer, {}, {},
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setBuffer(mBoneResources->GetBuffer()->Get())
                .setOffset(bonesBase)
                .setSize(mBoneResources->PaletteBytes()),
            {});
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eHost,
            vk::PipelineStageFlagBits::eTransfer, {}, {},
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eHostRead)
                .setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setBuffer(mExtractRingBuffer->Get())
                .setOffset(dstBase)
                .setSize(rangeBytes),
            {});

        commandBuffer.copyBuffer(mBoneResources->GetBuffer()->Get(),
                                 mExtractRingBuffer->Get(), regions);

        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eHost, {}, {},
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eHostRead)
                .setBuffer(mExtractRingBuffer->Get())
                .setOffset(dstBase)
                .setSize(rangeBytes),
            {});
    }

    bool GpuAnimPass::Impl::ReadbackBones(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t frameIndex, const std::uint32_t boneOffset,
        const std::uint32_t count, const std::span<Mat4> out) const
    {
        if (!mBoneResources || !mReadbackBuffer || count == 0 ||
            out.size() < count || mJointCount == 0)
            return false;

        const auto n = std::min({ count, mJointCount, GpuAnimPass::kMaxJoints,
                                  static_cast<std::uint32_t>(out.size()) });
        const auto byteCount = static_cast<vk::DeviceSize>(n) * sizeof(Mat4);
        const auto srcOff =
            mBoneResources->BonesByteOffset(frameIndex) +
            static_cast<vk::DeviceSize>(boneOffset) * sizeof(Mat4);

        mDevice->WaitIdle();

        auto cb = commandPool->CreateCommandBuffer();
        cb.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        cb.pipelineBarrier(
            vk::PipelineStageFlagBits::eVertexShader |
                vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eTransfer, {}, {},
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setBuffer(mBoneResources->GetBuffer()->Get())
                .setOffset(srcOff)
                .setSize(byteCount),
            {});
        const auto region =
            vk::BufferCopy().setSrcOffset(srcOff).setDstOffset(0).setSize(
                byteCount);
        cb.copyBuffer(mBoneResources->GetBuffer()->Get(),
                      mReadbackBuffer->Get(), region);
        cb.end();

        const auto submitInfo =
            vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(&cb);
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(), submitInfo);
        commandPool->FreeCommandBuffer(cb);

        const void* mapped = mReadbackBuffer->GetMapped();
        if (!mapped)
            return false;
        std::memcpy(out.data(), mapped, static_cast<std::size_t>(byteCount));
        return true;
    }

} // namespace FREYA_NAMESPACE
