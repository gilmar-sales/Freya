#pragma once

#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Internal/SynchronizedState.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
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
               const vk::Device                device,
               const vk::Queue                 graphicsQueue,
               const vk::Queue                 presentQueue,
               const vk::Queue                 transferQueue,
               const QueueFamilyIndices&       queueFamilyIndices,
               skr::Arc<MemoryAllocator>       allocator = nullptr);

        ~Device()
        {
            WaitIdle();
            // VMA must die while VkDevice is still valid.
            mAllocator.reset();
            mDevice.destroy();
        }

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
        void BeginDebugLabel(const vk::CommandBuffer&    cmd,
                             const char*                 name,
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

        vk::Device                mDevice;
        skr::Arc<MemoryAllocator> mAllocator;
        vk::Queue                 mGraphicsQueue;
        vk::Queue                 mPresentQueue;
        vk::Queue                 mTransferQueue;
        HostSynchronization       mQueueHostAccess;

        PFN_vkCmdBeginDebugUtilsLabelEXT mCmdBeginDebugLabel = nullptr;
        PFN_vkCmdEndDebugUtilsLabelEXT   mCmdEndDebugLabel   = nullptr;
    };
} // namespace FREYA_NAMESPACE
