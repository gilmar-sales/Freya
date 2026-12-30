#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Asset/MeshPoolGpu.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Internal/ParallelFor.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::uint32_t kInitialInstanceCapacity = 256;

        /// Instances per parallel chunk: below this the work stays on the
        /// calling thread (thread handoff would cost more than it saves).
        constexpr std::uint32_t kParallelInstanceGrain = 4096;

        /// Upper bound of minStorageBufferOffsetAlignment.
        constexpr std::uint32_t kVisibleAlignment = 256;

        /// count and staticBase, before the IDs.
        constexpr std::uint32_t kVisibleHeader = 2;

        float MillisecondsSince(
            const std::chrono::steady_clock::time_point start)
        {
            return std::chrono::duration<float, std::milli>(
                       std::chrono::steady_clock::now() - start)
                .count();
        }
    } // namespace

    IndirectDrawSystem::IndirectDrawSystem(
        const skr::Arc<Device>&                      device,
        const skr::Arc<CommandPool>&                 commandPool,
        const skr::Arc<MeshPool>&                    meshPool,
        const skr::Arc<MaterialDescriptorResources>& materials,
        const std::uint32_t frameCount, const vk::Pipeline cullPipeline,
        const vk::PipelineLayout       cullPipelineLayout,
        const vk::DescriptorSetLayout  cullSetLayout,
        const vk::DescriptorPool       cullDescriptorPool,
        std::vector<vk::DescriptorSet> cullDescriptorSets,
        const vk::Pipeline             expandPipeline,
        const vk::PipelineLayout       expandPipelineLayout,
        const vk::DescriptorSetLayout  expandSetLayout,
        const vk::DescriptorPool       expandDescriptorPool,
        std::vector<vk::DescriptorSet> expandDescriptorSets,
        skr::Arc<HiZPyramid> hiz, skr::Arc<Image> hizFallbackImage) :
        mDevice(device), mCommandPool(commandPool), mMeshPool(meshPool),
        mMaterials(materials), mFrameCount(std::max(1u, frameCount)),
        mCullPipeline(cullPipeline), mCullPipelineLayout(cullPipelineLayout),
        mCullSetLayout(cullSetLayout), mCullDescriptorPool(cullDescriptorPool),
        mCullDescriptorSets(std::move(cullDescriptorSets)),
        mExpandPipeline(expandPipeline),
        mExpandPipelineLayout(expandPipelineLayout),
        mExpandSetLayout(expandSetLayout),
        mExpandDescriptorPool(expandDescriptorPool),
        mExpandDescriptorSets(std::move(expandDescriptorSets)),
        mHiZ(std::move(hiz)), mHizFallbackImage(std::move(hizFallbackImage)),
        mStatics(
            frameCount,
            [this](const std::uint32_t materialId) {
                return mMaterials->IsDoubleSided(materialId);
            },
            [this](const std::uint32_t materialId) {
                return mMaterials->IsBlended(materialId);
            })
    {
        mFrames.resize(mFrameCount);
        mFrameCullDescVersion.assign(mFrameCount, 0);
        mFrameSceneVersion.assign(mFrameCount, 0);
        auto& vkDevice      = mDevice->Get();
        mImpostorSetLayout  = CreateImpostorSetLayout(vkDevice);
        const auto poolSize = vk::DescriptorPoolSize()
                                  .setType(vk::DescriptorType::eStorageBuffer)
                                  .setDescriptorCount(3 * mFrameCount);
        mImpostorPool       = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSize).setMaxSets(
                mFrameCount));
        const std::vector<vk::DescriptorSetLayout> layouts(
            mFrameCount, mImpostorSetLayout);
        const auto sets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(mImpostorPool)
                .setSetLayouts(layouts));
        for (std::uint32_t f = 0; f < mFrameCount; ++f)
            mFrames[f].impostorSet = sets[f];
        mImpostorBuffer =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(sizeof(ImpostorInfo) * kMaxImpostors)
                .Build();

        for (std::uint32_t f = 0; f < mFrameCount; ++f)
            ensureCapacityForFrame(f, kInitialInstanceCapacity);
        ensurePrevCapacity(kInitialInstanceCapacity);
        SyncMeshInfo();
    }

    IndirectDrawSystem::~IndirectDrawSystem()
    {
        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();
        vkDevice.destroyDescriptorPool(mImpostorPool);
        vkDevice.destroyDescriptorSetLayout(mImpostorSetLayout);
        vkDevice.destroyPipeline(mCullPipeline);
        vkDevice.destroyPipelineLayout(mCullPipelineLayout);
        vkDevice.destroyDescriptorPool(mCullDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mCullSetLayout);
        vkDevice.destroyPipeline(mExpandPipeline);
        vkDevice.destroyPipelineLayout(mExpandPipelineLayout);
        vkDevice.destroyDescriptorPool(mExpandDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mExpandSetLayout);
        mHiZ.reset();
        mHizFallbackImage.reset();
    }

    IndirectDrawSystem::FrameResources& IndirectDrawSystem::currentFrame()
    {
        return mFrames[mFrameIndex % mFrameCount];
    }

    std::uint32_t IndirectDrawSystem::listIndex(
        const std::uint32_t techniqueFilter)
    {
        if (techniqueFilter == kTechniqueFilterAll)
            return 0u;
        return 1u + std::min(techniqueFilter, kMaxMaterialTechniques - 1u);
    }

    vk::DescriptorSet IndirectDrawSystem::cullSetFor(
        const std::uint32_t list) const
    {
        return mCullDescriptorSets[mFrameIndex * kCullSetsPerFrame + list];
    }

    void IndirectDrawSystem::SetCullView(const Vec3&        cameraPos,
                                         const vk::Extent2D screenSize)
    {
        mCameraPos  = cameraPos;
        mScreenSize = screenSize;
    }

    void IndirectDrawSystem::SetMeshLodCull(const float pixelRef,
                                            const float step)
    {
        mLodPixelRef = std::max(1.0f, pixelRef);
        mLodStep     = std::max(1.01f, step);
    }

    void IndirectDrawSystem::ResizeHiZ(const vk::Extent2D extent)
    {
        if (!mHiZ)
            return;
        const auto pyramid = HiZPyramid::PyramidExtent(extent);
        mHiZ->Resize(pyramid.width, pyramid.height);
        mHiZ->Invalidate();
        bumpCullDescVersion();
        for (std::uint32_t f = 0; f < mFrameCount; ++f)
        {
            updateCullDescriptors(f);
            mFrameCullDescVersion[f] = mCullDescVersion;
        }
        mCullDescRefreshedThisFrame = false;
    }

    void IndirectDrawSystem::BuildHiZ(const skr::Arc<Image>& depthImage,
                                      const bool             reverseZ)
    {
        if (!mHiZ || !depthImage)
            return;
        const bool wasReady = mHiZ->IsReady();
        if (!mHiZ->IsValid())
        {
            const auto pyramid = HiZPyramid::PyramidExtent(mScreenSize);
            mHiZ->Resize(std::max(1u, pyramid.width),
                         std::max(1u, pyramid.height));
        }
        mHiZ->Build(mCommandPool, depthImage, reverseZ, mFrameIndex);
        if (!wasReady && mHiZ->IsReady())
            bumpCullDescVersion();
    }

    void IndirectDrawSystem::bumpCullDescVersion()
    {
        ++mCullDescVersion;
        if (mCullDescVersion == 0)
            mCullDescVersion = 1;
    }

    void IndirectDrawSystem::refreshCullDescriptorsIfNeeded()
    {
        if (mCullDescRefreshedThisFrame)
            return;
        if (mFrameIndex >= mFrameCullDescVersion.size())
            return;

        if (mFrameCullDescVersion[mFrameIndex] != mCullDescVersion)
        {
            updateCullDescriptors(mFrameIndex);
            mFrameCullDescVersion[mFrameIndex] = mCullDescVersion;
        }
        mCullDescRefreshedThisFrame = true;
    }

    void IndirectDrawSystem::ensureCapacity(const std::uint32_t instanceCount)
    {
        ensureCapacityForFrame(mFrameIndex, instanceCount);
        mSceneInstances.reserve(instanceCount);
        mSceneTransforms.reserve(instanceCount);
    }

    void IndirectDrawSystem::ensureCapacityForFrame(
        const std::uint32_t frameIndex, const std::uint32_t instanceCount)
    {
        if (frameIndex >= mFrames.size())
            return;

        auto& frame = mFrames[frameIndex];
        if (instanceCount <= frame.capacity && frame.sceneInstances &&
            frame.sourceTransforms && frame.sourceTransformsTRS &&
            std::ranges::all_of(frame.lists, [](const DrawListResources& l) {
                return l.indirect && l.drawCount;
            }))
            return;

        const auto capacity =
            std::max(instanceCount,
                     std::max(frame.capacity * 2, kInitialInstanceCapacity));

        // Cull outputs are written by compute and read by draws only, so
        // they live in device-local memory (no BAR / system-RAM spill).
        auto makeDrawList = [&]() {
            DrawListResources list;
            list.indirect =
                BufferBuilder(mDevice)
                    .SetUsage(BufferUsage::Indirect)
                    .SetSize(sizeof(vk::DrawIndexedIndirectCommand) * capacity)
                    .SetDeviceLocal()
                    .Build();
            // [0] single-sided range count, [1] double-sided range count.
            list.drawCount =
                BufferBuilder(mDevice)
                    .SetUsage(BufferUsage::Indirect)
                    .SetSize(sizeof(std::uint32_t) * 2)
                    .SetDeviceLocal()
                    .Build();
            return list;
        };

        frame.sceneInstances =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(sizeof(SceneInstance) * capacity)
                .Build();
        // Filled by ExpandTransforms on the GPU; every draw binds it as the
        // per-instance vertex buffer (indexed through firstInstance).
        frame.sourceTransforms =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Instance)
                .SetSize(sizeof(InstanceTransform) * capacity)
                .SetDeviceLocal()
                .Build();
        frame.sourceTransformsTRS =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(sizeof(SceneTransform) * capacity)
                .Build();
        for (auto& list : frame.lists)
            list = makeDrawList();
        frame.impostorCommand =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Indirect)
                .SetSize(sizeof(vk::DrawIndirectCommand))
                .SetDeviceLocal()
                .Build();
        frame.impostorSurvivors =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Instance)
                .SetSize(sizeof(std::uint32_t) * 2 * capacity)
                .SetDeviceLocal()
                .Build();
        frame.visibleStride =
            static_cast<std::uint32_t>(
                (sizeof(std::uint32_t) * (kVisibleHeader + capacity) +
                 kVisibleAlignment - 1) /
                kVisibleAlignment) *
            kVisibleAlignment;
        frame.visibleStatics =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(frame.visibleStride * (1u + kCpuCullViews))
                .Build();
        const std::array<std::uint32_t, kVisibleHeader> identity {};
        frame.visibleStatics->Copy(identity.data(), sizeof(identity), 0);
        frame.capacity = capacity;

        // The new buffers hold nothing: every static range and the per-frame
        // upload must be copied into them again.
        frame.pendingStaticExpand.clear();
        mStatics.MarkAllDirty(frameIndex);
        if (frameIndex < mFrameSceneVersion.size())
            mFrameSceneVersion[frameIndex] = 0;

        bumpCullDescVersion();
        updateCullDescriptors(frameIndex);
        updateExpandDescriptors(frameIndex);
        if (frameIndex < mFrameCullDescVersion.size())
            mFrameCullDescVersion[frameIndex] = mCullDescVersion;
    }

    void IndirectDrawSystem::ensurePrevCapacity(
        const std::uint32_t instanceCount)
    {
        if (instanceCount <= mPrevCapacity && mPrevSourceTransforms)
            return;

        const auto capacity =
            std::max(instanceCount,
                     std::max(mPrevCapacity * 2, kInitialInstanceCapacity));
        // Prefer growing only when idle path already ran; avoid an extra
        // waitIdle here — Buffer::~Buffer syncs if an in-flight slot held the
        // old allocation. Call ReserveSceneInstances with the high-water mark.
        mPrevSourceTransforms =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(sizeof(InstanceTransform) * capacity)
                .SetDeviceLocal()
                .Build();
        mPrevCapacity      = capacity;
        mPrevInstanceCount = 0;
        for (std::uint32_t f = 0; f < mFrameCount; ++f)
            updateExpandDescriptors(f);
    }

    void IndirectDrawSystem::updateCullDescriptors(
        const std::uint32_t frameIndex)
    {
        if (!mMeshInfoBuffer || !mMeshLodBuffer ||
            frameIndex >= mFrames.size() ||
            mCullDescriptorSets.size() < (frameIndex + 1u) * kCullSetsPerFrame)
        {
            return;
        }

        auto& frame = mFrames[frameIndex];
        if (!frame.sceneInstances || !frame.lists[0].indirect ||
            !frame.lists[0].drawCount)
        {
            return;
        }

        const auto cap = std::max(frame.capacity, 1u);
        const auto meshInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(mMeshInfoBuffer->Get())
                .setOffset(0)
                .setRange(sizeof(MeshInfo) * std::max(mMeshInfoCapacity, 1u));
        const auto sceneInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.sceneInstances->Get())
                .setOffset(0)
                .setRange(sizeof(SceneInstance) * cap);
        const auto lodInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(mMeshLodBuffer->Get())
                .setOffset(0)
                .setRange(sizeof(MeshLodInfo) * std::max(mMeshLodCapacity, 1u));

        const auto impostorInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(mImpostorBuffer->Get())
                .setRange(VK_WHOLE_SIZE);
        const auto commandInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.impostorCommand->Get())
                .setRange(VK_WHOLE_SIZE);
        const auto survivorInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.impostorSurvivors->Get())
                .setRange(VK_WHOLE_SIZE);
        const auto visibleInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.visibleStatics->Get())
                .setOffset(0)
                .setRange(frame.visibleStride);
        const auto transformInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.sourceTransforms->Get())
                .setRange(VK_WHOLE_SIZE);
        const auto storageWrite =
            [](const vk::DescriptorSet set, const std::uint32_t binding,
               const vk::DescriptorBufferInfo& info) {
                return vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(binding)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setPBufferInfo(&info);
            };
        const auto drawWrites = std::array {
            storageWrite(frame.impostorSet, 0, impostorInfo),
            storageWrite(frame.impostorSet, 1, survivorInfo),
            storageWrite(frame.impostorSet, 2, transformInfo),
        };
        mDevice->Get().updateDescriptorSets(drawWrites, nullptr);

        const bool useHiZ = mHiZ && mHiZ->IsReady() && mHiZ->GetSampledView();
        const auto hizView =
            useHiZ ? mHiZ->GetSampledView() : mHizFallbackImage->GetImageView();
        const auto hizSampler = mHiZ ? mHiZ->GetSampler() : vk::Sampler {};
        const auto hizInfo =
            vk::DescriptorImageInfo()
                .setSampler(hizSampler)
                .setImageView(hizView)
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        auto writeSet = [&](vk::DescriptorSet set, DrawListResources& list) {
            if (!list.indirect || !list.drawCount)
                return;
            const auto indirectInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(list.indirect->Get())
                    .setOffset(0)
                    .setRange(sizeof(vk::DrawIndexedIndirectCommand) * cap);
            const auto countInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(list.drawCount->Get())
                    .setOffset(0)
                    .setRange(sizeof(std::uint32_t) * 2);

            const auto writes = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(meshInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(sceneInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(2)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(indirectInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(5)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(lodInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(6)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(countInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(7)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(hizInfo),
                storageWrite(set, 8, impostorInfo),
                storageWrite(set, 9, commandInfo),
                storageWrite(set, 10, survivorInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(11)
                    .setDescriptorType(
                        vk::DescriptorType::eStorageBufferDynamic)
                    .setDescriptorCount(1)
                    .setBufferInfo(visibleInfo),
            };
            mDevice->Get().updateDescriptorSets(writes, nullptr);
        };

        const auto base = frameIndex * kCullSetsPerFrame;
        for (std::uint32_t l = 0; l < kCullSetsPerFrame; ++l)
            writeSet(mCullDescriptorSets[base + l], frame.lists[l]);
    }

    void IndirectDrawSystem::updateExpandDescriptors(
        const std::uint32_t frameIndex)
    {
        if (frameIndex >= mFrames.size() ||
            frameIndex >= mExpandDescriptorSets.size())
            return;

        auto& frame = mFrames[frameIndex];
        if (!frame.sceneInstances || !frame.sourceTransforms ||
            !frame.sourceTransformsTRS || !mPrevSourceTransforms)
            return;

        const auto cap = std::max(frame.capacity, 1u);
        const auto trsInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.sourceTransformsTRS->Get())
                .setOffset(0)
                .setRange(sizeof(SceneTransform) * cap);
        const auto sceneInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.sceneInstances->Get())
                .setOffset(0)
                .setRange(sizeof(SceneInstance) * cap);
        const auto sourceInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(frame.sourceTransforms->Get())
                .setOffset(0)
                .setRange(sizeof(InstanceTransform) * cap);
        const auto prevInfo =
            vk::DescriptorBufferInfo()
                .setBuffer(mPrevSourceTransforms->Get())
                .setOffset(0)
                .setRange(
                    sizeof(InstanceTransform) * std::max(mPrevCapacity, 1u));

        const auto set    = mExpandDescriptorSets[frameIndex];
        const auto writes = std::array {
            vk::WriteDescriptorSet()
                .setDstSet(set)
                .setDstBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(trsInfo),
            vk::WriteDescriptorSet()
                .setDstSet(set)
                .setDstBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(sceneInfo),
            vk::WriteDescriptorSet()
                .setDstSet(set)
                .setDstBinding(2)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(sourceInfo),
            vk::WriteDescriptorSet()
                .setDstSet(set)
                .setDstBinding(3)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(prevInfo),
        };
        mDevice->Get().updateDescriptorSets(writes, nullptr);
    }

    void IndirectDrawSystem::SyncMeshInfo()
    {
        // Read first: a change racing with the copy is picked up next time.
        mMeshRevision = MeshPoolGpuAccess::Revision(*mMeshPool);
        MeshPoolGpuAccess::FillMeshInfos(*mMeshPool, mMeshInfos);
        MeshPoolGpuAccess::FillMeshLods(*mMeshPool, mMeshLods);
        MeshPoolGpuAccess::FillImpostors(*mMeshPool, mImpostorInfos);
        if (!mImpostorInfos.empty())
        {
            mImpostorBuffer->Copy(mImpostorInfos.data(),
                                  sizeof(ImpostorInfo) * mImpostorInfos.size());
        }

        const auto meshCount =
            std::max(static_cast<std::uint32_t>(mMeshInfos.size()), 1u);
        const auto lodCount =
            std::max(static_cast<std::uint32_t>(mMeshLods.size()), 1u);

        bool rebind = false;
        if (meshCount > mMeshInfoCapacity || !mMeshInfoBuffer)
        {
            mDevice->WaitIdle();
            mMeshInfoBuffer =
                BufferBuilder(mDevice)
                    .SetUsage(BufferUsage::Storage)
                    .SetSize(sizeof(MeshInfo) * meshCount)
                    .Build();
            mMeshInfoCapacity = meshCount;
            rebind            = true;
        }
        if (lodCount > mMeshLodCapacity || !mMeshLodBuffer)
        {
            mDevice->WaitIdle();
            mMeshLodBuffer   = BufferBuilder(mDevice)
                                   .SetUsage(BufferUsage::Storage)
                                   .SetSize(sizeof(MeshLodInfo) * lodCount)
                                   .Build();
            mMeshLodCapacity = lodCount;
            rebind           = true;
        }

        if (rebind)
        {
            bumpCullDescVersion();
            for (std::uint32_t f = 0; f < mFrameCount; ++f)
            {
                updateCullDescriptors(f);
                if (f < mFrameCullDescVersion.size())
                    mFrameCullDescVersion[f] = mCullDescVersion;
            }
        }

        if (!mMeshInfos.empty())
        {
            mMeshInfoBuffer->Copy(mMeshInfos.data(),
                                  sizeof(MeshInfo) * mMeshInfos.size());
        }
        if (!mMeshLods.empty())
        {
            mMeshLodBuffer->Copy(mMeshLods.data(),
                                 sizeof(MeshLodInfo) * mMeshLods.size());
        }
    }

    SceneInstance IndirectDrawSystem::instanceAt(
        const std::uint32_t index) const
    {
        // Hidden is the safe fallback: a missing record must not be drawn.
        if (index < mStaticBase)
        {
            const auto statics = mStatics.Instances();
            if (index < statics.size())
                return statics[index];
        }
        else if (index - mStaticBase < mSceneInstances.size())
        {
            return mSceneInstances[index - mStaticBase];
        }
        return SceneInstance { .flags = SceneInstanceFlags::Hidden };
    }

    SceneTransform IndirectDrawSystem::transformAt(
        const std::uint32_t index) const
    {
        if (index < mStaticBase)
        {
            const auto statics = mStatics.Transforms();
            if (index < statics.size())
                return statics[index];
        }
        else if (index - mStaticBase < mSceneTransforms.size())
        {
            return mSceneTransforms[index - mStaticBase];
        }
        return SceneTransform {};
    }

    void IndirectDrawSystem::syncStatic()
    {
        // A material changed sidedness: the batches' flags are stale.
        const auto sidedness = mMaterials->SidednessRevision();
        if (sidedness != mSidednessRevision)
        {
            mSidednessRevision = sidedness;
            mStatics.RefreshSidedness();
        }

        // Photo of the store: the rest of this frame reads these values.
        mStaticBase          = mStatics.Capacity();
        mStaticSingleSided   = mStatics.SingleSidedCount();
        mStaticTechniqueMask = mStatics.TechniqueMask();
        mStaticRevision      = mStatics.Revision();

        if (mStaticBase != mSyncedStaticBase)
        {
            // The per-frame upload moved: every frame copies it again, and
            // prevSources (indexed by absolute id) starts over.
            mSyncedStaticBase  = mStaticBase;
            mPrevInstanceCount = 0;
            ++mSceneVersion;
        }

        mInstanceCount     = mStaticBase + mDynamicCount;
        mSingleSidedCount  = mStaticSingleSided + mDynamicSingleSided;
        mUsedTechniqueMask = mStaticTechniqueMask | mDynamicTechniqueMask;
        syncCullBlocks();
        // No per-frame instances: prevSources is not refreshed, so a later
        // frame must not read it as the previous pose.
        if (mDynamicCount == 0)
            mPrevInstanceCount = mStaticBase;

        auto& frame = currentFrame();
        if (mInstanceCount == 0)
        {
            frame.pendingStaticExpand.clear();
            return;
        }

        // The region may have shrunk since the ranges were copied.
        std::erase_if(frame.pendingStaticExpand, [&](StaticRange& r) {
            if (r.first >= mStaticBase)
                return true;
            r.count = std::min(r.count, mStaticBase - r.first);
            return false;
        });

        // Before TakeDirty: a rebuilt frame marks everything dirty.
        ensureCapacityForFrame(mFrameIndex, mInstanceCount);
        ensurePrevCapacity(mInstanceCount);
        for (const auto range : mStatics.TakeDirty(mFrameIndex))
        {
            const auto instances  = mStatics.Instances();
            const auto transforms = mStatics.Transforms();
            frame.sceneInstances->Copy(instances.data() + range.first,
                                       sizeof(SceneInstance) * range.count,
                                       sizeof(SceneInstance) * range.first);
            frame.sourceTransformsTRS->Copy(
                transforms.data() + range.first,
                sizeof(SceneTransform) * range.count,
                sizeof(SceneTransform) * range.first);
            frame.pendingStaticExpand.push_back(range);
        }
    }

    void IndirectDrawSystem::syncCullBlocks()
    {
        if (!mCpuCulling || (mBlocksStaticRevision == mStaticRevision &&
                             mBlocksMeshRevision == mMeshRevision))
            return;

        const auto        start = std::chrono::steady_clock::now();
        std::vector<Aabb> bounds;
        bounds.reserve(mMeshInfos.size());
        for (const auto& mesh : mMeshInfos)
        {
            Aabb box { Vec3(mesh.aabbMin), Vec3(mesh.aabbMax) };
            // An impostor is tested against the bounds of the whole object.
            if (mesh.impostor != 0u && mesh.impostor <= mImpostorInfos.size())
            {
                const auto& impostor = mImpostorInfos[mesh.impostor - 1u];
                box.Expand(
                    Aabb { Vec3(impostor.aabbMin), Vec3(impostor.aabbMax) });
            }
            bounds.push_back(box);
        }
        mCullBlocks.Build(mStatics.Instances(), mStatics.Transforms(), bounds);
        mVisibleScratch.resize(mCullBlocks.InstanceCount());
        mBlocksStaticRevision = mStaticRevision;
        mBlocksMeshRevision   = mMeshRevision;
        mCpuCullStats.buildMs = MillisecondsSince(start);
    }

    std::uint32_t IndirectDrawSystem::cpuCullView(const Mat4& viewProj)
    {
        if (!mCpuCulling || mStaticBase == 0 ||
            mBlocksStaticRevision != mStaticRevision ||
            mBlocksMeshRevision != mMeshRevision)
            return 0;

        // Cull passes of one camera (per technique, translucent) share it.
        for (std::uint32_t v = 0; v < mCullViewCount; ++v)
        {
            if (std::memcmp(&mCullViews[v].viewProj, &viewProj, sizeof(Mat4)) ==
                0)
                return 1 + v;
        }
        // A written region stays untouched until the next frame upload: a
        // recorded dispatch reads it.
        auto& frame = currentFrame();
        if (mCullViewCount == kCpuCullViews || !frame.visibleStatics)
            return 0;

        const auto    start  = std::chrono::steady_clock::now();
        std::uint32_t blocks = 0;
        const auto    visible =
            mCullBlocks.Cull(viewProj, mVisibleScratch.data(), blocks);

        const auto view   = mCullViewCount++;
        const auto offset = frame.visibleStride * (1u + view);
        const std::array<std::uint32_t, kVisibleHeader> header { visible,
                                                                 mStaticBase };
        frame.visibleStatics->Copy(header.data(), sizeof(header), offset);
        if (visible > 0)
        {
            frame.visibleStatics->Copy(
                mVisibleScratch.data(), sizeof(std::uint32_t) * visible,
                offset + sizeof(header));
        }
        mCullViews[view] = { .viewProj = viewProj, .visible = visible };

        mCpuCullStats.staticInstances  = mCullBlocks.InstanceCount();
        mCpuCullStats.visibleInstances = visible;
        mCpuCullStats.blocks           = mCullBlocks.BlockCount();
        mCpuCullStats.visibleBlocks    = blocks;
        mCpuCullStats.cullMs           = MillisecondsSince(start);
        return 1 + view;
    }

    CpuCullStats IndirectDrawSystem::GetCpuCullStats() const
    {
        if (!mCpuCulling || mStaticBase == 0)
            return {};
        return mCpuCullStats;
    }

    void IndirectDrawSystem::uploadFrameBuffers()
    {
        auto& frame = currentFrame();
        if (mDynamicCount == 0 || !frame.sceneInstances)
        {
            return;
        }

        // ExpandTransforms fills InstanceTransform (model/prevModel + meta).
        // Host only uploads scene meta + packed TRS.
        // Chunked so large scenes stream into the mapped buffers from
        // several threads (disjoint byte ranges). The per-frame upload
        // starts after the static region.
        ParallelFor(
            mDynamicCount, kParallelInstanceGrain * 4,
            [&](const std::uint32_t begin, const std::uint32_t end,
                std::uint32_t) {
                const auto n   = end - begin;
                const auto dst = mStaticBase + begin;
                frame.sceneInstances->Copy(
                    mSceneInstances.data() + begin, sizeof(SceneInstance) * n,
                    sizeof(SceneInstance) * dst);
                frame.sourceTransformsTRS->Copy(
                    mSceneTransforms.data() + begin, sizeof(SceneTransform) * n,
                    sizeof(SceneTransform) * dst);
            });
        mExpandedThisFrame = false;
    }

    void IndirectDrawSystem::beginFrameUpload(const std::uint32_t frameIndex)
    {
        mFrameIndex = frameIndex % mFrameCount;
        ++mFrameSerial;
        mCullDescRefreshedThisFrame = false;
        mExpandedThisFrame          = false;
        mCullViewCount              = 0;
    }

    void IndirectDrawSystem::stampSceneVersion()
    {
        ++mSceneVersion;
        if (mFrameIndex < mFrameSceneVersion.size())
            mFrameSceneVersion[mFrameIndex] = mSceneVersion;
    }

    void IndirectDrawSystem::CommitSceneFrame(const std::uint32_t frameIndex)
    {
        beginFrameUpload(frameIndex);
        // Before the early return: the mesh table can change (impostors set
        // or cleared) while the scene does not.
        if (MeshPoolGpuAccess::Revision(*mMeshPool) != mMeshRevision)
            SyncMeshInfo();

        // Before the early return too: static batches change while the
        // per-frame upload does not.
        syncStatic();

        if (mFrameIndex < mFrameSceneVersion.size() &&
            mFrameSceneVersion[mFrameIndex] == mSceneVersion)
            return;

        if (mInstanceCount > 0)
        {
            ensureCapacity(mInstanceCount);
            ensurePrevCapacity(mInstanceCount);
            refreshCullDescriptorsIfNeeded();
            mCullDescRefreshedThisFrame = false;
        }
        uploadFrameBuffers();
        if (mFrameIndex < mFrameSceneVersion.size())
            mFrameSceneVersion[mFrameIndex] = mSceneVersion;
    }

    void IndirectDrawSystem::BeginSceneInstances()
    {
        mStagingOpen = true;
        mStagingUploads.Begin();
    }

    StaticInstancesHandle IndirectDrawSystem::CreateStaticInstances(
        const std::span<const SceneInstanceUpload> instances)
    {
        return mStatics.Create(instances);
    }

    bool IndirectDrawSystem::UpdateStaticInstances(
        const StaticInstancesHandle                handle,
        const std::span<const SceneInstanceUpload> instances)
    {
        return mStatics.Update(handle, instances);
    }

    bool IndirectDrawSystem::SetStaticInstancesVisible(
        const StaticInstancesHandle handle, const bool visible)
    {
        return mStatics.SetVisible(handle, visible);
    }

    bool IndirectDrawSystem::DestroyStaticInstances(
        const StaticInstancesHandle handle)
    {
        return mStatics.Destroy(handle);
    }

    void IndirectDrawSystem::ReserveSceneInstances(const std::uint32_t count)
    {
        mStagingUploads.Reserve(count);

        // Grow GPU FiF slots up-front so End never hits Buffer::~ waitIdle.
        const auto total = mStatics.Capacity() + count;
        for (std::uint32_t f = 0; f < mFrameCount; ++f)
            ensureCapacityForFrame(f, total);
        ensurePrevCapacity(total);
        mSceneInstances.reserve(count);
        mSceneTransforms.reserve(count);
    }

    void IndirectDrawSystem::UploadSceneInstances(
        const std::span<const SceneInstanceUpload> uploads)
    {
        mStagingUploads.Upload(uploads);
    }

    void IndirectDrawSystem::finalizeStagingToHost()
    {
        const auto staging    = mStagingUploads.End();
        const auto count      = static_cast<std::uint32_t>(staging.size());
        mDynamicCount         = count;
        mDynamicSingleSided   = 0;
        mDynamicTechniqueMask = 0;

        // Empty is not "no scene": the static batches are synced after this.
        if (count == 0)
        {
            mSceneInstances.clear();
            mSceneTransforms.clear();
            return;
        }

        const auto isDoubleSided = [&](const SceneInstanceUpload& up) {
            return IsDoubleSidedInstance(
                up.transform, mMaterials->IsDoubleSided(up.material.Index()));
        };

        // Draw sidedness is a flag per instance, so order only by entity.
        const auto UploadSortKeyLess =
            [](const UploadSortKey& a, const UploadSortKey& b) {
                if (a.entityId != b.entityId)
                    return a.entityId < b.entityId;
                return a.uploadIndex < b.uploadIndex;
            };

        // Large scenes build keys, check order and fill the GPU-side arrays
        // in parallel chunks; per-chunk partial results avoid any locking.
        const auto chunks =
            ParallelForChunkCount(count, kParallelInstanceGrain);

        // Reused across frames: no per-frame heap allocation.
        auto& sortKeys = mSortKeys;
        sortKeys.resize(count);
        mChunkFlags.assign(chunks, 1u);
        ParallelFor(count, kParallelInstanceGrain,
                    [&](const std::uint32_t begin, const std::uint32_t end,
                        std::uint32_t) {
                        for (std::uint32_t i = begin; i < end; ++i)
                        {
                            sortKeys[i] = UploadSortKey {
                                .entityId    = staging[i].entityId,
                                .uploadIndex = i,
                            };
                        }
                    });

        // Order check per chunk, including each chunk's left boundary.
        ParallelFor(
            count, kParallelInstanceGrain,
            [&](const std::uint32_t begin, const std::uint32_t end,
                const std::uint32_t chunk) {
                for (std::uint32_t i = std::max(begin, 1u); i < end; ++i)
                {
                    if (UploadSortKeyLess(sortKeys[i], sortKeys[i - 1]))
                    {
                        mChunkFlags[chunk] = 0u;
                        return;
                    }
                }
            });
        const bool alreadySorted =
            std::ranges::all_of(mChunkFlags, [](auto f) { return f != 0u; });
        if (!alreadySorted)
        {
            // uploadIndex makes every key unique, so an unstable sort gives
            // the same order as stable_sort without its scratch buffer.
            std::sort(sortKeys.begin(), sortKeys.end(), UploadSortKeyLess);
        }

        mSceneInstances.resize(count);
        mSceneTransforms.resize(count);
        // InstanceTransform is filled on GPU by ExpandTransforms.

        // Per chunk: OR of technique bits, count of single-sided instances.
        mChunkMasks.assign(chunks, 0u);
        mChunkCounts.assign(chunks, 0u);
        ParallelFor(count, kParallelInstanceGrain,
                    [&](const std::uint32_t begin, const std::uint32_t end,
                        const std::uint32_t chunk) {
                        std::uint32_t mask        = 0;
                        std::uint32_t singleSided = 0;
                        for (std::uint32_t dst = begin; dst < end; ++dst)
                        {
                            const auto& key         = sortKeys[dst];
                            const auto& src         = staging[key.uploadIndex];
                            const bool  doubleSided = isDoubleSided(src);
                            singleSided += doubleSided ? 0u : 1u;

                            std::uint32_t techniqueId = src.techniqueId;
                            if (techniqueId >= kMaxMaterialTechniques)
                                techniqueId = 0;

                            // The app cannot set Freya's bits.
                            auto flags =
                                src.flags & ~kSceneInstanceInternalFlags;
                            if (src.boneOffset != kNoSkin)
                                flags |= SceneInstanceFlags::Skinned;
                            SetFlag(flags, SceneInstanceFlags::DoubleSided,
                                    doubleSided);
                            // The opaque pass discards blended materials.
                            if (mMaterials->IsBlended(src.material.Index()))
                                flags |= SceneInstanceFlags::Translucent;

                            mask |= (1u << techniqueId);

                            mSceneTransforms[dst] = src.transform;

                            mSceneInstances[dst] = SceneInstance {
                                .model       = Mat4(1.0f),
                                .meshId      = src.mesh.Index(),
                                .materialId  = src.material.Index(),
                                .entityId    = src.entityId,
                                .flags       = flags,
                                .techniqueId = techniqueId,
                                .boneOffset  = src.boneOffset,
                            };
                        }
                        mChunkMasks[chunk]  = mask;
                        mChunkCounts[chunk] = singleSided;
                    });

        for (std::uint32_t c = 0; c < chunks; ++c)
        {
            mDynamicTechniqueMask |= mChunkMasks[c];
            mDynamicSingleSided += mChunkCounts[c];
        }
    }

    void IndirectDrawSystem::EndSceneInstances(const std::uint32_t frameIndex)
    {
        mStagingOpen = false;
        beginFrameUpload(frameIndex);

        if (MeshPoolGpuAccess::Revision(*mMeshPool) != mMeshRevision)
            SyncMeshInfo();

        finalizeStagingToHost();
        syncStatic();

        if (mInstanceCount > 0)
        {
            ensureCapacity(mInstanceCount);
            ensurePrevCapacity(mInstanceCount);
            refreshCullDescriptorsIfNeeded();
            mCullDescRefreshedThisFrame = false;
        }

        uploadFrameBuffers();
        stampSceneVersion();
    }

    CullPushConstants IndirectDrawSystem::makeCullPushConstants(
        const Mat4& viewProj, const CullMode mode, const bool reverseZ,
        const std::uint32_t techniqueFilter, const bool impostors)
    {
        if (mode == CullMode::Camera && mHiZMotionSerial != mFrameSerial)
        {
            bool viewChanged = !mHasLastCullViewProj;
            if (!viewChanged)
            {
                for (int col = 0; col < 4 && !viewChanged; ++col)
                    for (int row = 0; row < 4; ++row)
                        viewChanged |=
                            std::abs(viewProj[col][row] -
                                     mLastCullViewProj[col][row]) > 1e-5f;
            }
            mLastCullViewProj    = viewProj;
            mHasLastCullViewProj = true;
            mHiZSafeForFrame     = !viewChanged;
            mHiZMotionSerial     = mFrameSerial;
        }

        CullPushConstants pc {};
        pc.viewProj      = viewProj;
        pc.cameraPos     = Vec4(mCameraPos, 0.0f);
        pc.screenSize    = Vec2(static_cast<float>(mScreenSize.width),
                                static_cast<float>(mScreenSize.height));
        pc.instanceCount = mInstanceCount;
        pc.cullMode      = static_cast<std::uint32_t>(mode);
        pc.reverseZ      = reverseZ ? CullFlags::ReverseZ : CullFlags::None;
        pc.hizEnabled = (mHiZSafeForFrame && mode == CullMode::Camera && mHiZ &&
                         mHiZ->IsReady())
                            ? CullFlags::HizEnabled
                            : CullFlags::None;
        pc.lodPixelRef      = mLodPixelRef;
        pc.lodStep          = mLodStep;
        pc.techniqueFilter  = techniqueFilter;
        pc.singleSidedCount = mSingleSidedCount;
        pc.maxDraws         = currentFrame().capacity;
        pc.hizDepthBias     = 1e-4f;

        // Cull dumps replay the camera view with the "all techniques" filter.
        // Every camera cull of a frame (all-technique or per-technique)
        // carries the same view state, so any of them stands in for it.
        if (mode == CullMode::Camera)
        {
            mLastCullPushConstants                 = pc;
            mLastCullPushConstants.techniqueFilter = kTechniqueFilterAll;
        }
        // Added after the dump copy: replays draw meshes only.
        if (impostors)
            pc.cullMode |= kCullImpostorsBit;
        return pc;
    }

    void IndirectDrawSystem::DispatchCull(
        const Mat4& viewProj, const CullMode mode, const bool reverseZ,
        const std::uint32_t techniqueFilter)
    {
        const CullRequest request { viewProj, mode, techniqueFilter };
        DispatchCullBatch(std::span(&request, 1), reverseZ);
    }

    void IndirectDrawSystem::DispatchCullBatch(
        const std::span<const CullRequest> requests, const bool reverseZ)
    {
        if (mInstanceCount == 0 || requests.empty())
            return;

        static_assert(kCullSetsPerFrame <= 32, "list bitmask is 32-bit");
        std::array<BatchEntry, kCullSetsPerFrame> batch {};
        std::uint32_t                             batchSize = 0;
        std::uint32_t                             usedLists = 0;

        for (const auto& request : requests)
        {
            const auto list = listIndex(request.techniqueFilter);
            const auto bit  = 1u << list;
            if ((usedLists & bit) != 0)
            {
                recordCullBatch(std::span(batch.data(), batchSize));
                batchSize = 0;
                usedLists = 0;
            }
            // Growing the buffers first keeps the view's region in them.
            ensureExpandedThisFrame();
            batch[batchSize++] = BatchEntry {
                .pc = makeCullPushConstants(
                    request.viewProj, request.mode, reverseZ,
                    request.techniqueFilter, request.impostors),
                .list = list,
                .view = cpuCullView(request.viewProj),
            };
            usedLists |= bit;
        }
        recordCullBatch(std::span(batch.data(), batchSize));
    }

    void IndirectDrawSystem::DispatchCullExact(const CullPushConstants& pc)
    {
        if (pc.instanceCount == 0 && mInstanceCount == 0)
            return;

        CullPushConstants local = pc;
        if (local.instanceCount == 0)
            local.instanceCount = mInstanceCount;
        if (local.maxDraws == 0)
            local.maxDraws = currentFrame().capacity;
        // The ranges count the instances uploaded to this system (sidedness
        // comes from their flags), whatever the recorded dump says.
        local.singleSidedCount = mSingleSidedCount;

        mLastCullPushConstants = local;
        mCameraPos =
            Vec3(local.cameraPos.x, local.cameraPos.y, local.cameraPos.z);
        mScreenSize = vk::Extent2D {
            static_cast<std::uint32_t>(std::max(local.screenSize.x, 1.0f)),
            static_cast<std::uint32_t>(std::max(local.screenSize.y, 1.0f))
        };

        const BatchEntry entry { .pc   = local,
                                 .list = listIndex(local.techniqueFilter) };
        recordCullBatch(std::span(&entry, 1));
    }

    void IndirectDrawSystem::dispatchExpand(const std::uint32_t firstInstance,
                                            const std::uint32_t count,
                                            const std::uint32_t prevCount)
    {
        auto& cb = mCommandPool->GetCommandBuffer();

        ExpandPushConstants epc {};
        epc.instanceCount = count;
        epc.prevCount     = prevCount;
        epc.firstInstance = firstInstance;
        cb.pushConstants(mExpandPipelineLayout,
                         vk::ShaderStageFlagBits::eCompute, 0, sizeof(epc),
                         &epc);
        cb.dispatch((count + 63u) / 64u, 1, 1);
    }

    void IndirectDrawSystem::ensureExpandedThisFrame()
    {
        if (mExpandedThisFrame || mInstanceCount == 0)
            return;

        auto& frame = currentFrame();
        if (!frame.sourceTransformsTRS || !frame.sceneInstances ||
            !frame.sourceTransforms || !mPrevSourceTransforms)
            return;

        // Nothing was copied into this frame since its last expansion.
        const bool dynamic = mDynamicCount > 0;
        if (!dynamic && frame.pendingStaticExpand.empty())
            return;

        updateExpandDescriptors(mFrameIndex);

        auto& cb = mCommandPool->GetCommandBuffer();

        const auto hostToExpand = std::array {
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eHostWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(frame.sourceTransformsTRS->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eHostWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(frame.sceneInstances->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eHostWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(frame.sourceTransforms->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite |
                                  vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(mPrevSourceTransforms->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
        };
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eHost |
                               vk::PipelineStageFlagBits::eTransfer |
                               vk::PipelineStageFlagBits::eComputeShader,
                           vk::PipelineStageFlagBits::eComputeShader, {},
                           nullptr, hostToExpand, nullptr);

        cb.bindPipeline(vk::PipelineBindPoint::eCompute, mExpandPipeline);
        cb.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, mExpandPipelineLayout, 0, 1,
            &mExpandDescriptorSets[mFrameIndex], 0, nullptr);

        // Static ranges are disjoint from each other and from the dynamic
        // range, so no barrier is needed between the dispatches.
        for (const auto range : frame.pendingStaticExpand)
            dispatchExpand(range.first, range.count, 0);
        frame.pendingStaticExpand.clear();

        if (dynamic)
        {
            dispatchExpand(mStaticBase, mDynamicCount, mPrevInstanceCount);

            const auto expandToCopy = std::array {
                vk::BufferMemoryBarrier()
                    .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                    .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setBuffer(frame.sourceTransforms->Get())
                    .setOffset(0)
                    .setSize(VK_WHOLE_SIZE),
            };
            cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                               vk::PipelineStageFlagBits::eTransfer, {},
                               nullptr, expandToCopy, nullptr);

            // Only the per-frame range has motion; static ranges never read
            // prev.
            const auto copyBytes = sizeof(InstanceTransform) *
                                   static_cast<vk::DeviceSize>(mDynamicCount);
            const auto offset    = sizeof(InstanceTransform) *
                                   static_cast<vk::DeviceSize>(mStaticBase);
            const auto region =
                vk::BufferCopy()
                    .setSrcOffset(offset)
                    .setDstOffset(offset)
                    .setSize(copyBytes);
            cb.copyBuffer(frame.sourceTransforms->Get(),
                          mPrevSourceTransforms->Get(), 1, &region);
            mPrevInstanceCount = mInstanceCount;
        }

        const auto copyToCull = std::array {
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(frame.sceneInstances->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eTransferRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(frame.sourceTransforms->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
        };
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader |
                               vk::PipelineStageFlagBits::eTransfer,
                           vk::PipelineStageFlagBits::eComputeShader, {},
                           nullptr, copyToCull, nullptr);

        mExpandedThisFrame = true;
    }

    void IndirectDrawSystem::recordCullBatch(
        const std::span<const BatchEntry> batch)
    {
        if (batch.empty())
            return;

        std::uint32_t maxCount = mInstanceCount;
        for (const auto& entry : batch)
            maxCount = std::max(maxCount, entry.pc.instanceCount);
        if (maxCount == 0)
            return;

        ensureExpandedThisFrame();
        refreshCullDescriptorsIfNeeded();

        auto& frame = currentFrame();
        auto& cb    = mCommandPool->GetCommandBuffer();

        // 1) Earlier draws may still read these lists (indirect args, draw
        //    counts) and earlier culls may still write them. Order both before
        //    the counter reset and the new cull writes (WAR + WAW). Host writes
        //    need no barrier: they are visible to the queue at submit time.
        const auto beforeReset =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eTransferWrite |
                                  vk::AccessFlagBits::eShaderWrite);
        cb.pipelineBarrier(
            vk::PipelineStageFlagBits::eDrawIndirect |
                vk::PipelineStageFlagBits::eVertexInput |
                vk::PipelineStageFlagBits::eVertexShader |
                vk::PipelineStageFlagBits::eComputeShader |
                vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eTransfer |
                vk::PipelineStageFlagBits::eComputeShader,
            {}, beforeReset, nullptr, nullptr);

        for (const auto& entry : batch)
        {
            auto& list = frame.lists[entry.list];
            if (list.drawCount)
                cb.fillBuffer(list.drawCount->Get(), 0,
                              sizeof(std::uint32_t) * 2, 0);
        }

        // A camera cull restarts the impostor draw; only those that allow
        // impostors append to it.
        const bool camera = std::ranges::any_of(batch, [](const auto& e) {
            return (e.pc.cullMode & ~kCullImpostorsBit) ==
                   static_cast<std::uint32_t>(CullMode::Camera);
        });
        if (camera)
        {
            const vk::DrawIndirectCommand empty { 6, 0, 0, 0 };
            cb.updateBuffer(frame.impostorCommand->Get(), 0, sizeof(empty),
                            &empty);
        }

        // 2) Counter reset → cull atomics / reads.
        const auto resetToCull =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite);
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                           vk::PipelineStageFlagBits::eComputeShader, {},
                           resetToCull, nullptr, nullptr);

        // 3) All views back to back: they write disjoint lists, so the GPU
        //    is free to overlap them.
        cb.bindPipeline(vk::PipelineBindPoint::eCompute, mCullPipeline);
        for (const auto& entry : batch)
        {
            const auto set    = cullSetFor(entry.list);
            const auto offset = frame.visibleStride * entry.view;
            cb.bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                  mCullPipelineLayout, 0, 1, &set, 1, &offset);
            cb.pushConstants(mCullPipelineLayout,
                             vk::ShaderStageFlagBits::eCompute, 0,
                             sizeof(CullPushConstants), &entry.pc);
            auto count = std::max(entry.pc.instanceCount, mInstanceCount);
            // The listed static slots stand in for the whole static region.
            if (entry.view != 0)
                count =
                    mCullViews[entry.view - 1].visible + (count - mStaticBase);
            const auto groups = (count + 63u) / 64u;
            cb.dispatch(groups, 1, 1);
        }

        // 4) Cull outputs → indirect args; ExpandTransforms output (frame
        //    sourceTransforms) → per-instance vertex attributes.
        const auto toDraw =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eIndirectCommandRead |
                                  vk::AccessFlagBits::eVertexAttributeRead |
                                  vk::AccessFlagBits::eShaderRead);
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                           vk::PipelineStageFlagBits::eDrawIndirect |
                               vk::PipelineStageFlagBits::eVertexInput |
                               vk::PipelineStageFlagBits::eVertexShader,
                           {}, toDraw, nullptr, nullptr);
    }

    ImpostorDraw IndirectDrawSystem::GetImpostorDraw() const
    {
        if (mInstanceCount == 0)
            return {};
        const auto& frame = mFrames[mFrameIndex % mFrameCount];
        return ImpostorDraw { .set     = frame.impostorSet,
                              .command = frame.impostorCommand->Get() };
    }

    bool IndirectDrawSystem::ReadbackImpostorSurvivors(
        const std::uint32_t frameIndex, std::vector<std::uint32_t>& outIds)
    {
        outIds.clear();
        const auto& frame = mFrames[frameIndex % mFrameCount];
        if (!frame.impostorCommand)
            return false;

        const auto survivorBytes =
            sizeof(std::uint32_t) * 2 *
            static_cast<std::size_t>(std::max(frame.capacity, 1u));
        auto command   = BufferBuilder(mDevice)
                             .SetUsage(BufferUsage::Readback)
                             .SetSize(sizeof(vk::DrawIndirectCommand))
                             .Build();
        auto survivors = BufferBuilder(mDevice)
                             .SetUsage(BufferUsage::Readback)
                             .SetSize(survivorBytes)
                             .Build();

        mDevice->WaitIdle();
        auto cmd = mCommandPool->CreateCommandBuffer();
        cmd.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        cmd.copyBuffer(
            frame.impostorCommand->Get(), command->Get(),
            vk::BufferCopy().setSize(sizeof(vk::DrawIndirectCommand)));
        cmd.copyBuffer(frame.impostorSurvivors->Get(), survivors->Get(),
                       vk::BufferCopy().setSize(survivorBytes));
        cmd.end();
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(),
                               vk::SubmitInfo().setCommandBuffers(cmd));
        mCommandPool->FreeCommandBuffer(cmd);

        command->InvalidateForHostRead();
        survivors->InvalidateForHostRead();
        const auto count = std::min(
            static_cast<const vk::DrawIndirectCommand*>(command->GetMapped())
                ->instanceCount,
            frame.capacity);
        const auto* data =
            static_cast<const std::uint32_t*>(survivors->GetMapped());
        for (std::uint32_t i = 0; i < count; ++i)
            outIds.push_back(data[i * 2]);
        return true;
    }

    void IndirectDrawSystem::CaptureCullInputs(CullFrameSnapshot& out) const
    {
        out.pushConstants = mLastCullPushConstants;
        out.meshes        = mMeshInfos;
        out.lods          = mMeshLods;
        out.instances.clear();
        out.sources.clear();
        // Holes are not part of the frame: leave them out of the dump.
        for (std::uint32_t i = 0; i < mInstanceCount; ++i)
        {
            const auto inst = instanceAt(i);
            if (HasFlag(inst.flags, SceneInstanceFlags::Hidden))
                continue;
            const auto M = transformAt(i).ToMatrix();

            out.instances.push_back(inst);
            out.instances.back().model = M;
            out.sources.push_back(InstanceTransform {
                .model      = M,
                .prevModel  = M,
                .materialId = inst.materialId,
                .entityId   = inst.entityId,
                .flags      = inst.flags,
                .boneOffset = inst.boneOffset,
            });
        }
        out.pushConstants.instanceCount =
            static_cast<std::uint32_t>(out.instances.size());
        out.hiz.present = mHiZ && mHiZ->IsValid();
        out.hiz.ready   = mHiZ && mHiZ->IsReady();
        out.hiz.enabled = mLastCullPushConstants.hizEnabled != CullFlags::None;
        if (mHiZ && mHiZ->IsValid())
        {
            const auto extent = mHiZ->GetExtent();
            out.hiz.width     = extent.width;
            out.hiz.height    = extent.height;
            out.hiz.mipCount  = mHiZ->GetMipLevels();
            out.hiz.file      = "hiz.r32f";
        }
    }

    bool IndirectDrawSystem::ReadbackCullOutputs(
        const std::uint32_t frameIndex, const std::uint32_t techniqueFilter,
        std::uint32_t& outDrawCount, std::vector<CullSurvivor>& outSurvivors)
    {
        outDrawCount = 0;
        outSurvivors.clear();

        if (mFrames.empty())
            return false;

        const auto prevFrame = mFrameIndex;
        mFrameIndex          = frameIndex % mFrameCount;

        auto& frame = currentFrame();
        auto& list  = frame.lists[listIndex(techniqueFilter)];
        if (!list.drawCount || !list.indirect)
        {
            mFrameIndex = prevFrame;
            return false;
        }

        const auto countBytes = sizeof(std::uint32_t) * 2;
        const auto maxDraws   = frame.capacity;
        // Survivors are identified through each command's firstInstance
        // (the source instance index).
        const auto compactBytes = sizeof(vk::DrawIndexedIndirectCommand) *
                                  static_cast<std::size_t>(maxDraws);

        auto countStaging =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Readback)
                .SetSize(countBytes)
                .Build();
        auto compactStaging =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Readback)
                .SetSize(compactBytes)
                .Build();
        if (!countStaging || !countStaging->GetMapped() || !compactStaging ||
            !compactStaging->GetMapped())
        {
            mFrameIndex = prevFrame;
            return false;
        }

        mDevice->WaitIdle();

        auto cb = mCommandPool->CreateCommandBuffer();
        cb.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

        const auto barriers = std::array {
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eIndirectCommandRead)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(list.drawCount->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eIndirectCommandRead)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                .setBuffer(list.indirect->Get())
                .setOffset(0)
                .setSize(VK_WHOLE_SIZE),
        };
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader |
                               vk::PipelineStageFlagBits::eDrawIndirect |
                               vk::PipelineStageFlagBits::eVertexInput,
                           vk::PipelineStageFlagBits::eTransfer, {}, 0, nullptr,
                           static_cast<std::uint32_t>(barriers.size()),
                           barriers.data(), 0, nullptr);

        cb.copyBuffer(list.drawCount->Get(), countStaging->Get(),
                      vk::BufferCopy().setSize(countBytes));
        cb.copyBuffer(list.indirect->Get(), compactStaging->Get(),
                      vk::BufferCopy().setSize(compactBytes));
        cb.end();

        const auto submitInfo =
            vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(&cb);
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(), submitInfo);
        mCommandPool->FreeCommandBuffer(cb);

        // Two ranges: single-sided in slots [0, nSingle), double-sided in
        // [nSingle, maxDraws).
        std::array<std::uint32_t, 2> counts {};
        std::memcpy(counts.data(), countStaging->GetMapped(), countBytes);
        const auto singleSize = std::min(mSingleSidedCount, maxDraws);
        counts[0]             = std::min(counts[0], singleSize);
        counts[1]             = std::min(counts[1], maxDraws - singleSize);
        outDrawCount          = counts[0] + counts[1];

        const auto* draws = static_cast<const vk::DrawIndexedIndirectCommand*>(
            compactStaging->GetMapped());
        outSurvivors.resize(outDrawCount);
        for (std::uint32_t i = 0; i < outDrawCount; ++i)
        {
            const auto slot = i < counts[0] ? i : singleSize + (i - counts[0]);
            const auto source        = draws[slot].firstInstance;
            outSurvivors[i].slot     = slot;
            outSurvivors[i].entityId = kPickMissId;
            outSurvivors[i].meshId   = 0;
            if (source < mInstanceCount)
            {
                const auto inst          = instanceAt(source);
                outSurvivors[i].entityId = inst.entityId;
                outSurvivors[i].meshId   = inst.meshId;
            }
        }
        mFrameIndex = prevFrame;
        return true;
    }

    bool IndirectDrawSystem::ReadbackCullOutputsAggregated(
        const std::uint32_t frameIndex, std::uint32_t& outDrawCount,
        std::vector<CullSurvivor>& outSurvivors)
    {
        outDrawCount = 0;
        outSurvivors.clear();

        std::vector<CullSurvivor> merged;
        merged.reserve(64);

        auto appendUnique = [&](const std::vector<CullSurvivor>& part) {
            for (const auto& s : part)
            {
                bool found = false;
                for (const auto& e : merged)
                {
                    if (e.entityId == s.entityId)
                    {
                        found = true;
                        break;
                    }
                }
                if (!found)
                    merged.push_back(s);
            }
        };

        std::uint32_t             count = 0;
        std::vector<CullSurvivor> part;
        // Technique lists hold Camera opaque survivors (DeferredGeometry).
        for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
        {
            if (!ReadbackCullOutputs(frameIndex, t, count, part))
                return false;
            appendUnique(part);
        }
        // Main list is reused by Translucent / Shadow; still include whatever
        // remains (typically translucent survivors at end of frame).
        if (!ReadbackCullOutputs(frameIndex, kTechniqueFilterAll, count, part))
            return false;
        appendUnique(part);

        outSurvivors = std::move(merged);
        outDrawCount = static_cast<std::uint32_t>(outSurvivors.size());
        return true;
    }

    bool IndirectDrawSystem::CaptureHiZ(CullHiZDump& out)
    {
        out = {};
        if (!mHiZ || !mHiZ->IsValid())
            return false;

        const auto extent = mHiZ->GetExtent();
        out.present       = true;
        out.ready         = mHiZ->IsReady();
        out.enabled  = mLastCullPushConstants.hizEnabled != CullFlags::None;
        out.width    = extent.width;
        out.height   = extent.height;
        out.mipCount = mHiZ->GetMipLevels();
        out.file     = "hiz.r32f";
        if (!out.ready)
            return true;
        return mHiZ->ReadbackMips(mCommandPool, out.pixels);
    }

    bool IndirectDrawSystem::UploadHiZFromDump(const CullHiZDump& dump)
    {
        if (!mHiZ || !dump.present || dump.pixels.empty() || dump.width == 0 ||
            dump.height == 0)
            return false;

        if (!mHiZ->UploadMips(mCommandPool, dump.width, dump.height,
                              dump.pixels))
            return false;

        bumpCullDescVersion();
        mCullDescRefreshedThisFrame = false;
        refreshCullDescriptorsIfNeeded();
        return true;
    }

    void IndirectDrawSystem::ExecuteDraws(
        const bool bindMaterials, const vk::PipelineLayout pipelineLayout,
        const std::uint32_t techniqueFilter, const DrawCulling culling)
    {
        executeList(listIndex(techniqueFilter), bindMaterials, pipelineLayout,
                    culling);
    }

    IndirectDrawSystem::SceneGpuView IndirectDrawSystem::PrepareSceneGpuView()
    {
        SceneGpuView view {};
        if (mInstanceCount == 0)
            return view;
        ensureExpandedThisFrame();
        auto& frame = currentFrame();
        if (!frame.sceneInstances || !frame.sourceTransforms ||
            !mMeshInfoBuffer || !mMeshLodBuffer)
            return view;
        view.meshInfo      = mMeshInfoBuffer->Get();
        view.meshLods      = mMeshLodBuffer->Get();
        view.instances     = frame.sceneInstances->Get();
        view.transforms    = frame.sourceTransforms->Get();
        view.instanceCount = mInstanceCount;
        return view;
    }

    void IndirectDrawSystem::BindInstanceGeometry()
    {
        auto& frame = currentFrame();
        if (!frame.sourceTransforms)
            return;
        frame.sourceTransforms->Bind(mCommandPool);
        mMeshPool->BindGeometry(mCommandPool);
    }

    void IndirectDrawSystem::executeList(
        const std::uint32_t listId, const bool bindMaterials,
        const vk::PipelineLayout pipelineLayout, const DrawCulling culling)
    {
        if (mInstanceCount == 0)
            return;

        auto& frame = currentFrame();
        auto& list  = frame.lists[listId];
        auto& cb    = mCommandPool->GetCommandBuffer();
        if (!list.indirect || !list.drawCount || !frame.sourceTransforms)
            return;

        // Per-instance attributes come straight from the expanded transforms:
        // each indirect command's firstInstance is its source index.
        frame.sourceTransforms->Bind(mCommandPool);
        mMeshPool->BindGeometry(mCommandPool);

        if (bindMaterials && pipelineLayout)
        {
            cb.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, pipelineLayout, 1, 1,
                &mMaterials->GetBindlessSet(), 0, nullptr);
        }

        constexpr auto kStride = sizeof(vk::DrawIndexedIndirectCommand);
        const auto     singleSidedCount =
            std::min(mSingleSidedCount, mInstanceCount);
        const auto doubleSidedCount = mInstanceCount - singleSidedCount;
        const bool perMaterialCull = culling == DrawCulling::BackfaceByMaterial;

        if (singleSidedCount > 0)
        {
            if (perMaterialCull)
                cb.setCullMode(vk::CullModeFlagBits::eBack);
            cb.drawIndexedIndirectCount(
                list.indirect->Get(), 0, list.drawCount->Get(), 0,
                singleSidedCount, kStride);
        }

        if (doubleSidedCount > 0)
        {
            if (perMaterialCull)
                cb.setCullMode(vk::CullModeFlagBits::eNone);
            cb.drawIndexedIndirectCount(
                list.indirect->Get(), singleSidedCount * kStride,
                list.drawCount->Get(), sizeof(std::uint32_t), doubleSidedCount,
                kStride);
        }

        // Leave the safe default for anything drawn afterwards.
        if (perMaterialCull)
            cb.setCullMode(vk::CullModeFlagBits::eNone);
    }

} // namespace FREYA_NAMESPACE
