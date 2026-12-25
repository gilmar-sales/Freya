#pragma once

#include "Freya/Core/ShaderPass.hpp"

#include <Skirnir/Common/Arc.hpp>

#include <cstring>
#include <functional>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    class Buffer;
    class ComputeHost;
    class ComputeContext;

    /// Device-local storage usable as SSBO, UBO or indirect dispatch arguments.
    class FRA_API ComputeRawBuffer
    {
      public:
        struct Storage;
        explicit ComputeRawBuffer(skr::Arc<Storage> storage);

        [[nodiscard]] std::size_t SizeBytes() const;
        void                      UploadBytes(std::span<const std::byte> data,
                                              std::size_t                offset = 0);

        /// Flush pending compute work and wait for the copy.
        void ReadBytes(std::span<std::byte> destination,
                       std::size_t          offset = 0) const;

        /// Copy after rendering. The span is valid only during the callback.
        void ReadAsyncBytes(
            std::function<void(std::span<const std::byte>)> callback) const;

      private:
        friend class ComputeBindings;
        friend class ComputeCommandList;
        skr::Arc<Storage> mStorage;
    };

    /// Offsets and sizes are element counts. Match the GLSL array stride.
    template <ShaderData T>
    class ComputeBuffer final : public ComputeRawBuffer
    {
      public:
        using ComputeRawBuffer::ComputeRawBuffer;

        [[nodiscard]] std::size_t Size() const
        {
            return SizeBytes() / sizeof(T);
        }

        void Upload(std::span<const T> values, std::size_t offset = 0)
        {
            checkRange(offset, values.size());
            UploadBytes(std::as_bytes(values), offset * sizeof(T));
        }

        [[nodiscard]] std::vector<T> Read() const { return Read(0, Size()); }

        [[nodiscard]] std::vector<T> Read(std::size_t offset,
                                          std::size_t count) const
        {
            checkRange(offset, count);
            std::vector<T> result(count);
            ReadBytes(std::as_writable_bytes(std::span(result)),
                      offset * sizeof(T));
            return result;
        }

        void ReadAsync(std::function<void(std::span<const T>)> callback) const
        {
            if (!callback)
                throw std::invalid_argument("Missing compute read callback");

            ReadAsyncBytes([fn = std::move(callback)](auto bytes) {
                // Mapped memory need not meet the alignment of T.
                std::vector<T> values(bytes.size() / sizeof(T));
                std::memcpy(values.data(), bytes.data(), bytes.size());
                fn(values);
            });
        }

      private:
        void checkRange(std::size_t offset, std::size_t count) const
        {
            if (offset > Size() || count > Size() - offset)
                throw std::out_of_range("Compute buffer range");
        }
    };
} // namespace FREYA_NAMESPACE
