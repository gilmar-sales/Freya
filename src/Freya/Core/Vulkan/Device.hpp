#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Internal/SynchronizedState.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string_view>
#include <type_traits>
#include <vector>

namespace FREYA_NAMESPACE
{
    class Buffer;

    /**
     * @brief Struct containing queue family indices for graphics, present, and
     * transfer queues.
     *
     * Used to determine queue family support for buffer sharing modes and
     * command pool creation.
     */
    struct QueueFamilyIndices
    {
        std::optional<uint32_t>
            graphicsFamily; ///< Queue family for graphics commands
        std::optional<uint32_t>
            presentFamily; ///< Queue family for presentation
        std::optional<uint32_t>
            transferFamily; ///< Queue family for transfer commands

        /**
         * @brief Checks if all required queue families are present.
         * @return true if graphicsFamily, presentFamily, and transferFamily all
         * have values
         */
        [[nodiscard]] bool isComplete() const
        {
            return graphicsFamily.has_value() && presentFamily.has_value() &&
                   transferFamily.has_value();
        }

        /**
         * @brief Checks if all queue families are unique (no sharing).
         * @return true if graphics family differs from present and transfer
         * families
         */
        [[nodiscard]] bool isUnique() const
        {
            return graphicsFamily.value() != presentFamily.value() &&
                   graphicsFamily.value() != transferFamily.value();
        }
    };

    /**
     * @brief Logical device wrapper with queue families and command submission.
     *
     * Wraps a Vulkan logical device and associated queues (graphics, present,
     * transfer). The device is destroyed in destructor. Uses QueueFamilyIndices
     * to track queue family properties for buffer/image sharing mode decisions.
     *
     * @param physicalDevice   Physical device reference
     * @param device            Logical device handle
     * @param graphicsQueue      Graphics queue handle
     * @param presentQueue       Present queue handle
     * @param transferQueue      Transfer queue handle
     * @param queueFamilyIndices Queue family indices for this device
     */
    class Device
    {
      public:
        Device(const skr::Arc<PhysicalDevice>& physicalDevice,
               const vk::Device device, const vk::Queue graphicsQueue,
               const vk::Queue presentQueue, const vk::Queue transferQueue,
               const QueueFamilyIndices& queueFamilyIndices,
               skr::Arc<MemoryAllocator> allocator = nullptr);

        ~Device();

        /**
         * @brief Conversion operator to check if device is valid.
         * @return true if mDevice is non-null
         */
        operator bool() const { return mDevice; }

        /**
         * @brief Returns the underlying Vulkan device handle.
         * @return Reference to vk::Device
         */
        vk::Device& Get() { return mDevice; }

        /**
         * @brief Returns the graphics queue handle.
         * @return Reference to vk::Queue
         */
        vk::Queue& GetGraphicsQueue() { return mGraphicsQueue; }

        /**
         * @brief Returns the present queue handle.
         * @return Reference to vk::Queue
         */
        vk::Queue& GetPresentQueue() { return mPresentQueue; }

        /**
         * @brief Returns the transfer queue handle.
         * @return Reference to vk::Queue
         */
        vk::Queue& GetTransferQueue() { return mTransferQueue; }

        /**
         * @brief Returns the physical device reference.
         * @return Reference to PhysicalDevice
         */
        /// Outcome of LoadPipelineCache.
        enum class PipelineCacheLoad : std::uint8_t
        {
            Empty,     ///< No blob given; cache starts empty
            Seeded,    ///< Blob accepted as initial data
            Discarded, ///< Blob built for another GPU/driver; starts empty
        };

        /**
         * @brief Replaces the pipeline cache, seeded from @p data when the
         * blob's header matches this GPU and driver.
         */
        PipelineCacheLoad LoadPipelineCache(std::span<const std::byte> data);

        /// Records that the driver reported VK_ERROR_DEVICE_LOST. A lost
        /// device is never waited on again; its objects are only released.
        void MarkLost() { mLost.store(true); }

        [[nodiscard]] bool IsLost() const { return mLost.load(); }

        /// Cache passed to every pipeline creation; null until loaded.
        [[nodiscard]] vk::PipelineCache GetPipelineCache() const
        {
            return mPipelineCache;
        }

        /// Serialized cache for SavePipelineCache(); empty if none.
        [[nodiscard]] std::vector<std::byte> SavePipelineCache() const;

        skr::Arc<PhysicalDevice> GetPhysicalDevice() { return mPhysicalDevice; }

        /**
         * @brief Returns the queue family indices structure.
         * @return Reference to QueueFamilyIndices
         */
        QueueFamilyIndices& GetQueueFamilyIndices()
        {
            return mQueueFamilyIndices;
        }

        /**
         * @brief True when @p format can be sampled from an optimal-tiling
         * image on this device (including the BC feature, if needed).
         */
        [[nodiscard]] bool SupportsSampledFormat(vk::Format format) const;

        /**
         * @brief True when debug object names reach the driver (the
         * VK_EXT_debug_utils device entry point is loaded).
         */
        [[nodiscard]] bool ObjectNamesEnabled() const
        {
            return mSetObjectName != nullptr;
        }

        /**
         * @brief Names a Vulkan object for debuggers and validation messages.
         *
         * Does nothing and allocates nothing when ObjectNamesEnabled() is
         * false. An empty name clears the object's name.
         */
        template <typename T>
        void SetObjectName(const T& object, std::string_view name) const
        {
            using CType        = typename T::CType;
            const auto    raw  = static_cast<CType>(object);
            std::uint64_t bits = 0;
            if constexpr (std::is_pointer_v<CType>)
                bits = reinterpret_cast<std::uint64_t>(raw);
            else
                bits = static_cast<std::uint64_t>(raw);
            SetObjectNameRaw(T::objectType, bits, name);
        }

        /**
         * @brief Begins a Vulkan debug-utils label on the command buffer.
         *
         * No-op when the extension is unavailable or in Release builds.
         * Uses a neutral gray when no color is provided.
         */
        void BeginDebugLabel(const vk::CommandBuffer& cmd,
                             const char*              name) const;

        /**
         * @brief Begins a colored Vulkan debug-utils label.
         */
        void BeginDebugLabel(const vk::CommandBuffer& cmd, const char* name,
                             const std::array<float, 4>& color) const;

        /**
         * @brief Begins a debug-utils label from a shared DebugRegion.
         */
        void BeginDebugLabel(const vk::CommandBuffer& cmd,
                             const DebugRegion&       region) const;

        /**
         * @brief Ends the current Vulkan debug-utils label.
         */
        void EndDebugLabel(const vk::CommandBuffer& cmd) const;

        void SubmitAndWait(vk::Queue queue, vk::SubmitInfo submitInfo) const;

        /**
         * @name Deferred destruction
         *
         * Retire() queues a destroy callback instead of idling the device.
         * It runs once the GPU is done with everything that could still use
         * the object: all graphics-queue work submitted so far, plus the
         * command buffers being recorded right now (see BeginRecording).
         * Progress is tracked with a timeline semaphore signaled by every
         * graphics-queue Submit; CollectRetired() frees what has completed
         * (called each frame and after WaitIdle).
         *
         * Thread-safe. The callback must not capture an Arc<Device>.
         * @{
         */
        void Retire(std::function<void()> destroy) const;

        /// Marks a frame command buffer as recording; objects retired until
        /// the matching EndRecording also wait for that buffer's submission.
        [[nodiscard]] std::uint64_t BeginRecording() const;

        /// Call right after the recording's submit (or when it is dropped
        /// without being submitted).
        void EndRecording(std::uint64_t recordingId) const;

        /// Runs the destroy callbacks whose GPU work has completed.
        void CollectRetired() const;
        /** @} */

        /**
         * @name Writes to buffers the GPU may be reading
         *
         * A buffer shared by every frame slot cannot be written by the host
         * while a frame is in flight. Write() copies at once when the graphics
         * queue has nothing pending, and otherwise keeps the bytes for the
         * next frame's command buffer (RecordPendingWrites), which orders
         * them after the frames already submitted. Offsets and sizes must be
         * multiples of 4.
         * @{
         */
        void Write(Buffer& buffer, const void* data, std::uint64_t size,
                   std::uint64_t offset = 0) const;

        /// Nothing submitted or being recorded on the graphics queue.
        [[nodiscard]] bool IsGraphicsIdle() const;

        /// Records the kept writes. A recording dropped unsubmitted gives
        /// them back through AbandonRecording; 0 is a command buffer that
        /// is submitted and waited by the caller.
        void RecordPendingWrites(vk::CommandBuffer cmd,
                                 std::uint64_t     recordingId = 0) const;

        /// EndRecording for a command buffer that is never submitted.
        void AbandonRecording(std::uint64_t recordingId) const;

        /// Forgets the kept writes that overlap a range about to be filled
        /// another way, or of a buffer being destroyed.
        void DiscardWrites(const Buffer& buffer, std::uint64_t offset = 0,
                           std::uint64_t size = ~std::uint64_t { 0 }) const;
        /** @} */

        // All framework queue operations share one host gate, including
        // aliases of the same VkQueue. Native handles require external sync.
        vk::Result Submit(vk::Queue queue, const vk::SubmitInfo& submitInfo,
                          vk::Fence fence = {}) const;
        vk::Result Present(const vk::PresentInfoKHR& presentInfo) const;
        void       WaitIdle() const;

        /**
         * @brief VMA sub-allocator owning all device memory.
         * Null until DeviceBuilder attaches it right after
         * logical-device creation.
         */
        skr::Arc<MemoryAllocator>& GetAllocator() { return mAllocator; }
        [[nodiscard]] const skr::Arc<MemoryAllocator>& GetAllocator() const
        {
            return mAllocator;
        }

      private:
        skr::Arc<PhysicalDevice> mPhysicalDevice;

        QueueFamilyIndices mQueueFamilyIndices;

        vk::Device mDevice;

        vk::PipelineCache mPipelineCache {};

        std::atomic<bool>         mLost { false };
        skr::Arc<MemoryAllocator> mAllocator;
        vk::Queue                 mGraphicsQueue;
        vk::Queue                 mPresentQueue;
        vk::Queue                 mTransferQueue;
        HostSynchronization       mQueueHostAccess;

        struct RetiredObject
        {
            std::function<void()>      destroy;
            std::uint64_t              retireValue = 0;
            std::vector<std::uint64_t> pendingRecordings;
        };

        [[nodiscard]] std::uint64_t completedTimelineValue() const;
        void SetObjectNameRaw(vk::ObjectType type, std::uint64_t handle,
                              std::string_view name) const;

        void collectRetired(bool deviceIdle) const;

        struct PendingWrite
        {
            Buffer*                buffer = nullptr;
            std::uint64_t          offset = 0;
            std::vector<std::byte> bytes;
        };
        /// Copies the kept writes of host-visible buffers. Caller holds
        /// mWriteMutex and knows the queue is idle.
        void applyMappedWrites() const;
        void keepWrite(PendingWrite&& write) const;

        mutable std::mutex                mWriteMutex;
        mutable std::vector<PendingWrite> mWrites;
        /// Recorded in a command buffer that has not been submitted yet.
        mutable std::vector<std::pair<std::uint64_t, std::vector<PendingWrite>>>
            mRecordedWrites;

        vk::Semaphore mTimeline;
        /// Last value a graphics-queue submit will signal (guarded by
        /// mQueueHostAccess for increments; read under mRetireMutex too).
        mutable std::uint64_t mTimelineSubmitted = 0;

        mutable std::mutex                 mRetireMutex;
        mutable std::vector<RetiredObject> mRetired;
        mutable std::vector<std::uint64_t> mOpenRecordings;
        mutable std::uint64_t              mNextRecordingId = 1;

        PFN_vkSetDebugUtilsObjectNameEXT mSetObjectName      = nullptr;
        PFN_vkCmdBeginDebugUtilsLabelEXT mCmdBeginDebugLabel = nullptr;
        PFN_vkCmdEndDebugUtilsLabelEXT   mCmdEndDebugLabel   = nullptr;
    };
} // namespace FREYA_NAMESPACE
