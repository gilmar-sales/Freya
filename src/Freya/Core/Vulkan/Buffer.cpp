#include "Freya/Core/Vulkan/Buffer.hpp"

#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"

#include <cstring>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Releases the VMA buffer once the GPU no longer uses it.
     *
     * Deferred through Device::Retire instead of idling the device, so
     * growing or replacing a buffer mid-session does not stall the frame.
     */
    Buffer::~Buffer()
    {
        if (!mBuffer)
            return;
        mDevice->DiscardWrites(*this);
        mMapped                     = nullptr;
        MemoryAllocator* allocator  = mDevice->GetAllocator().get();
        const auto       buffer     = static_cast<VkBuffer>(mBuffer);
        const auto       allocation = mAllocation;
        mDevice->Retire([allocator, buffer, allocation] {
            allocator->DestroyBuffer(buffer, allocation);
        });
        mAllocation = {};
        mBuffer     = vk::Buffer {};
    }

    /**
     * @brief Binds this buffer to the current command buffer.
     *
     * Uses buffer usage type to determine binding method:
     * - Vertex: bindVertexBuffers at binding 0
     * - Index: bindIndexBuffer
     * - Instance: bindVertexBuffers at binding 1
     *
     * @param commandPool Command pool with current command buffer
     */
    void Buffer::Bind(const skr::Arc<CommandPool>& commandPool) const
    {
        constexpr vk::DeviceSize offsets[] = { 0 };
        switch (mUsage)
        {
            case BufferUsage::Vertex:
                commandPool->GetCommandBuffer().bindVertexBuffers(
                    0, 1, &mBuffer, offsets);
                break;
            case BufferUsage::Index:
                commandPool->GetCommandBuffer().bindIndexBuffer(
                    mBuffer, 0, vk::IndexType::eUint32);
                break;
            case BufferUsage::Instance:
                commandPool->GetCommandBuffer().bindVertexBuffers(
                    1, 1, &mBuffer, offsets);
                break;
            default:
                break;
        }
    }

    void Buffer::InvalidateForHostRead() const
    {
        if (mHostCoherent || !mInfo.hostVisible)
            return;
        mDevice->GetAllocator()->Invalidate(mAllocation, 0, VK_WHOLE_SIZE);
    }

    /**
     * @brief Copies data into buffer memory via the persistent mapping.
     *
     * Falls back to a one-shot vmaMapMemory when no persistent mapping
     * exists (GpuOnly buffers). Non-coherent ranges are flushed via VMA.
     *
     * @param data  Source data pointer
     * @param size  Size of data to copy
     * @param offset Offset into buffer (default 0)
     */
    void Buffer::Copy(const void* data, const std::uint64_t size,
                      const std::uint64_t offset)
    {
        if (mSize < size + offset || data == nullptr || size == 0)
        {
            assert(false && "Buffer::Copy out of bounds or null data.");
            return;
        }

        auto& allocator = mDevice->GetAllocator();

        if (mMapped)
        {
            std::memcpy(static_cast<std::byte*>(mMapped) + offset, data, size);
            if (!mHostCoherent)
                allocator->Flush(mAllocation, offset, size);
            return;
        }

        if (!mInfo.hostVisible)
        {
            assert(false && "Buffer::Copy on a non-mappable (device-local) "
                            "buffer; upload through a staging copy.");
            return;
        }

        void* mapped = nullptr;
        mapped       = allocator->Map(mAllocation);
        if (mapped == nullptr)
            return;

        std::memcpy(static_cast<std::byte*>(mapped) + offset, data, size);

        if (!mHostCoherent)
            allocator->Flush(mAllocation, offset, size);
        allocator->Unmap(mAllocation);
    }

} // namespace FREYA_NAMESPACE
