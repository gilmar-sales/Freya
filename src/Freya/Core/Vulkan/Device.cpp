#include "Freya/Core/Vulkan/Device.hpp"

#include <cstring>

#include <vulkan/vulkan.h>

#include <algorithm>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::array<float, 4> kNeutralLabelColor { 0.70f, 0.70f, 0.70f,
                                                            1.0f };
    } // namespace

    Device::Device(const skr::Arc<PhysicalDevice>& physicalDevice,
                   const vk::Device                device,
                   const vk::Queue                 graphicsQueue,
                   const vk::Queue                 presentQueue,
                   const vk::Queue                 transferQueue,
                   const QueueFamilyIndices&       queueFamilyIndices,
                   skr::Arc<MemoryAllocator>
                       allocator) :
        mPhysicalDevice(physicalDevice), mDevice(device),
        mGraphicsQueue(graphicsQueue), mPresentQueue(presentQueue),
        mTransferQueue(transferQueue), mQueueFamilyIndices(queueFamilyIndices),
        mAllocator(std::move(allocator))
    {
        const auto timelineType =
            vk::SemaphoreTypeCreateInfo()
                .setSemaphoreType(vk::SemaphoreType::eTimeline)
                .setInitialValue(0);
        mTimeline = mDevice.createSemaphore(
            vk::SemaphoreCreateInfo().setPNext(&timelineType));

        mSetObjectName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
            mDevice.getProcAddr("vkSetDebugUtilsObjectNameEXT"));

#ifndef NDEBUG
        mCmdBeginDebugLabel =
            reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
                mDevice.getProcAddr("vkCmdBeginDebugUtilsLabelEXT"));
        mCmdEndDebugLabel = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
            mDevice.getProcAddr("vkCmdEndDebugUtilsLabelEXT"));
#endif
    }

    void Device::BeginDebugLabel(const vk::CommandBuffer& cmd,
                                 const char*              name) const
    {
        BeginDebugLabel(cmd, name, kNeutralLabelColor);
    }

    void Device::BeginDebugLabel(const vk::CommandBuffer&    cmd,
                                 const char*                 name,
                                 const std::array<float, 4>& color) const
    {
#ifndef NDEBUG
        if (!mCmdBeginDebugLabel || name == nullptr)
            return;

        VkDebugUtilsLabelEXT label {};
        label.sType      = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
        label.pLabelName = name;
        label.color[0]   = color[0];
        label.color[1]   = color[1];
        label.color[2]   = color[2];
        label.color[3]   = color[3];
        mCmdBeginDebugLabel(static_cast<VkCommandBuffer>(cmd), &label);
#else
        (void) cmd;
        (void) name;
        (void) color;
#endif
    }

    void Device::BeginDebugLabel(const vk::CommandBuffer& cmd,
                                 const DebugRegion&       region) const
    {
        BeginDebugLabel(cmd, region.name, region.color);
    }

    void Device::EndDebugLabel(const vk::CommandBuffer& cmd) const
    {
#ifndef NDEBUG
        if (!mCmdEndDebugLabel)
            return;

        mCmdEndDebugLabel(static_cast<VkCommandBuffer>(cmd));
#else
        (void) cmd;
#endif
    }

    Device::~Device()
    {
        if (!mLost.load())
            WaitIdle();
        // Nothing can still be executing: release everything, including
        // objects tied to recordings that were never submitted.
        collectRetired(true);
        if (mTimeline)
            mDevice.destroySemaphore(mTimeline);
        if (mPipelineCache)
            mDevice.destroyPipelineCache(mPipelineCache);
        // VMA must die while VkDevice is still valid.
        mAllocator.reset();
        mDevice.destroy();
    }

    Device::PipelineCacheLoad Device::LoadPipelineCache(
        const std::span<const std::byte> data)
    {
        if (mPipelineCache)
        {
            mDevice.destroyPipelineCache(mPipelineCache);
            mPipelineCache = vk::PipelineCache {};
        }

        // VkPipelineCacheHeaderVersionOne: headerSize, headerVersion,
        // vendorID, deviceID, pipelineCacheUUID[VK_UUID_SIZE].
        constexpr std::size_t kHeaderSize = 32;
        const auto            props = mPhysicalDevice->Get().getProperties();
        const auto            word  = [&](const std::size_t offset) {
            std::uint32_t value = 0;
            std::memcpy(&value, data.data() + offset, sizeof(value));
            return value;
        };
        const bool matches =
            data.size() >= kHeaderSize && word(0) >= kHeaderSize &&
            word(4) == 1 && word(8) == props.vendorID &&
            word(12) == props.deviceID &&
            std::memcmp(data.data() + 16, props.pipelineCacheUUID.data(),
                        VK_UUID_SIZE) == 0;

        vk::PipelineCacheCreateInfo info;
        if (matches)
            info.setInitialDataSize(data.size()).setPInitialData(data.data());
        mPipelineCache = mDevice.createPipelineCache(info);

        if (matches)
            return PipelineCacheLoad::Seeded;
        return data.empty() ? PipelineCacheLoad::Empty
                            : PipelineCacheLoad::Discarded;
    }

    std::vector<std::byte> Device::SavePipelineCache() const
    {
        if (!mPipelineCache)
            return {};
        const auto raw = mDevice.getPipelineCacheData(mPipelineCache);
        std::vector<std::byte> out(raw.size());
        if (!raw.empty())
            std::memcpy(out.data(), raw.data(), raw.size());
        return out;
    }

    namespace
    {
        bool HasTimelineSubmitInfo(const void* pNext)
        {
            for (auto* node = static_cast<const VkBaseInStructure*>(pNext);
                 node != nullptr;
                 node = node->pNext)
            {
                if (node->sType ==
                    VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO)
                    return true;
            }
            return false;
        }
    } // namespace

    vk::Result Device::Submit(vk::Queue             queue,
                              const vk::SubmitInfo& submitInfo,
                              vk::Fence             fence) const
    {
        return mQueueHostAccess.WithLock([&] {
            // Graphics-queue submits also signal the retirement timeline.
            // Values increase in submission order on one queue, so a
            // completed value covers every earlier submit.
            // A caller that already chains timeline info (one struct per
            // submit) keeps its own values; the retire timeline is skipped
            // for that submit and its objects wait for the next submit.
            if (!mTimeline || queue != mGraphicsQueue ||
                HasTimelineSubmitInfo(submitInfo.pNext))
                return queue.submit(1, &submitInfo, fence);

            const std::uint64_t value = mTimelineSubmitted + 1;

            std::vector<vk::Semaphore> signals(
                submitInfo.pSignalSemaphores,
                submitInfo.pSignalSemaphores + submitInfo.signalSemaphoreCount);
            signals.push_back(mTimeline);
            // Binary semaphores ignore their value.
            std::vector<std::uint64_t> values(signals.size(), 0);
            values.back() = value;

            auto timelineInfo =
                vk::TimelineSemaphoreSubmitInfo().setSignalSemaphoreValues(
                    values);
            timelineInfo.pNext = submitInfo.pNext;

            auto augmented = submitInfo;
            augmented.setSignalSemaphores(signals).setPNext(&timelineInfo);

            const auto result = queue.submit(1, &augmented, fence);
            if (result == vk::Result::eSuccess)
            {
                std::lock_guard lock(mRetireMutex);
                mTimelineSubmitted = value;
            }
            return result;
        });
    }

    std::uint64_t Device::completedTimelineValue() const
    {
        if (!mTimeline)
            return 0;
        return mDevice.getSemaphoreCounterValue(mTimeline);
    }

    bool Device::SupportsSampledFormat(const vk::Format format) const
    {
        const bool isBc = format == vk::Format::eBc5UnormBlock ||
                          format == vk::Format::eBc7UnormBlock;
        if (isBc && !mPhysicalDevice->Get().getFeatures().textureCompressionBC)
            return false;

        const auto properties =
            mPhysicalDevice->Get().getFormatProperties(format);
        return static_cast<bool>(properties.optimalTilingFeatures &
                                 vk::FormatFeatureFlagBits::eSampledImage);
    }

    void Device::SetObjectNameRaw(const vk::ObjectType   type,
                                  const std::uint64_t    handle,
                                  const std::string_view name) const
    {
        if (!mSetObjectName || handle == 0)
            return;

        const std::string                   terminated(name);
        const VkDebugUtilsObjectNameInfoEXT info {
            .sType        = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
            .pNext        = nullptr,
            .objectType   = static_cast<VkObjectType>(type),
            .objectHandle = handle,
            .pObjectName  = name.empty() ? nullptr : terminated.c_str(),
        };
        mSetObjectName(static_cast<VkDevice>(mDevice), &info);
    }

    void Device::Retire(std::function<void()> destroy) const
    {
        if (!destroy)
            return;
        std::lock_guard lock(mRetireMutex);
        mRetired.push_back(RetiredObject {
            .destroy           = std::move(destroy),
            .retireValue       = mTimelineSubmitted,
            .pendingRecordings = mOpenRecordings,
        });
    }

    std::uint64_t Device::BeginRecording() const
    {
        std::lock_guard lock(mRetireMutex);
        const auto      id = mNextRecordingId++;
        mOpenRecordings.push_back(id);
        return id;
    }

    void Device::EndRecording(const std::uint64_t recordingId) const
    {
        std::lock_guard lock(mRetireMutex);
        std::erase(mOpenRecordings, recordingId);
        // The recording's submit (if any) is at or before the latest
        // submitted value — later submits only make this conservative.
        for (auto& object : mRetired)
        {
            if (std::erase(object.pendingRecordings, recordingId) > 0)
                object.retireValue =
                    std::max(object.retireValue, mTimelineSubmitted);
        }
    }

    void Device::CollectRetired() const
    {
        collectRetired(false);
    }

    void Device::collectRetired(const bool deviceIdle) const
    {
        std::vector<std::function<void()>> ready;
        {
            const auto      completed = completedTimelineValue();
            std::lock_guard lock(mRetireMutex);
            if (mRetired.empty())
                return;
            std::erase_if(mRetired, [&](RetiredObject& object) {
                const bool done =
                    deviceIdle || (object.pendingRecordings.empty() &&
                                   object.retireValue <= completed);
                if (done)
                    ready.push_back(std::move(object.destroy));
                return done;
            });
        }
        // Outside the lock: a destroy may retire further objects.
        for (auto& destroy : ready)
            destroy();
    }

    vk::Result Device::Present(const vk::PresentInfoKHR& presentInfo) const
    {
        return mQueueHostAccess.WithLock([&] {
            return mPresentQueue.presentKHR(&presentInfo);
        });
    }

    void Device::WaitIdle() const
    {
        mQueueHostAccess.WithLock([&] { mDevice.waitIdle(); });
        // Everything submitted has completed; recordings still open keep
        // their objects alive until they are submitted.
        collectRetired(false);
    }

    void Device::SubmitAndWait(vk::Queue queue, vk::SubmitInfo submitInfo) const
    {
        vk::Fence fence = mDevice.createFence({});
        try
        {
            if (Submit(queue, submitInfo, fence) != vk::Result::eSuccess)
                throw std::runtime_error("Device::SubmitAndWait submit failed");
            const auto result =
                mDevice.waitForFences(1, &fence, VK_TRUE, UINT64_MAX);
            if (result != vk::Result::eSuccess)
                throw std::runtime_error("Device::SubmitAndWait fence wait "
                                         "failed.");
        }
        catch (...)
        {
            mDevice.destroyFence(fence);
            throw;
        }
        mDevice.destroyFence(fence);
    }
} // namespace FREYA_NAMESPACE
