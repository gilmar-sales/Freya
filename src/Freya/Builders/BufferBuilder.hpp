#pragma once

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/Device.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Fluent builder for creating Buffer objects.
     *
     * Configures size, data, and usage type before building.
     * Handles memory allocation based on buffer type.
     *
     * @param device Device reference
     */
    class BufferBuilder
    {
      public:
        /**
         * @brief Constructs builder with device reference.
         * @param device Device reference
         */
        explicit BufferBuilder(const skr::Arc<Device>& device) : mDevice(device)
        {
        }

        /**
         * @brief Sets buffer size in bytes.
         * @param size Buffer size
         * @return Reference to this for chaining
         */
        BufferBuilder& SetSize(const std::uint64_t size)
        {
            mSize = size;

            return *this;
        }

        /**
         * @brief Sets initial data to upload to buffer.
         * @tparam T Data type
         * @param data Pointer to data
         * @return Reference to this for chaining
         */
        template <typename T>
        BufferBuilder& SetData(T* data)
        {
            mData = static_cast<void*>(data);

            return *this;
        }

        /**
         * @brief Sets buffer usage type.
         * @param usage Buffer usage type
         * @return Reference to this for chaining
         */
        BufferBuilder& SetUsage(const BufferUsage usage)
        {
            mUsage = usage;
            return *this;
        }

        /**
         * @brief Places the buffer in device-local, non-mappable memory.
         *
         * Use for buffers the CPU never writes after creation: GPU-produced
         * data (cull outputs, compute scratch) or data uploaded through a
         * staging copy (mesh vertices/indices). Keeps them out of the small
         * host-visible BAR heap and guarantees VRAM placement on systems
         * without Resizable BAR. Incompatible with SetData / Buffer::Copy.
         * @return Reference to this for chaining
         */
        BufferBuilder& SetDeviceLocal(const bool deviceLocal = true)
        {
            mDeviceLocal = deviceLocal;
            return *this;
        }

        /**
         * @brief Builds and returns the Buffer object.
         * @return Shared pointer to created Buffer
         */
        skr::Arc<Buffer> Build();

      private:
        skr::Arc<Device> mDevice; ///< Device reference

        std::uint64_t mSize  = 0;                    ///< Buffer size in bytes
        void*         mData  = nullptr;              ///< Initial data to upload
        BufferUsage   mUsage = BufferUsage::Staging; ///< Buffer usage type
        bool          mDeviceLocal = false; ///< GPU-only (not host-mapped)
    };

} // namespace FREYA_NAMESPACE
