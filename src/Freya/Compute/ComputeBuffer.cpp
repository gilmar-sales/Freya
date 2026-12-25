#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Compute/ComputeHost.hpp"
#include "Freya/Compute/ComputeResources.hpp"

#include <cstring>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    namespace
    {
        void CheckRange(const std::size_t size, const std::size_t offset,
                        const std::size_t count)
        {
            if (offset > size || count > size - offset)
                throw std::out_of_range("Compute buffer range");
        }

        /// Copy to a host buffer and hand it to @p callback once the GPU ran.
        void EnqueueReadback(
            ComputeHost& host, const skr::Arc<Buffer>& source,
            const std::size_t offset, const std::size_t size,
            std::function<void(std::span<const std::byte>)> callback)
        {
            auto staging = BufferBuilder(host.GetDevice())
                               .SetUsage(BufferUsage::Readback)
                               .SetSize(size)
                               .Build();

            ComputeCommand command;
            command.record = [source, staging, offset,
                              size](const vk::CommandBuffer cmd) {
                cmd.copyBuffer(source->Get(), staging->Get(),
                               vk::BufferCopy(offset, 0, size));
                const vk::MemoryBarrier toHost(
                    vk::AccessFlagBits::eTransferWrite,
                    vk::AccessFlagBits::eHostRead);
                cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                    vk::PipelineStageFlagBits::eHost, {},
                                    toHost, {}, {});
            };
            command.complete = [staging, size, fn = std::move(callback)] {
                staging->InvalidateForHostRead();
                fn({ static_cast<const std::byte*>(staging->GetMapped()),
                     size });
            };
            host.Enqueue(ComputeStage::AfterRendering, std::move(command));
        }
    } // namespace

    ComputeRawBuffer::ComputeRawBuffer(skr::Arc<Storage> storage) :
        mStorage(std::move(storage))
    {
    }

    std::size_t ComputeRawBuffer::SizeBytes() const
    {
        return mStorage->buffer->GetSize();
    }

    void ComputeRawBuffer::UploadBytes(const std::span<const std::byte> data,
                                       const std::size_t                offset)
    {
        CheckRange(SizeBytes(), offset, data.size());
        if (data.empty())
            return;

        const auto host = ComputeHost::Lock(mStorage->host);
        auto       staging =
            BufferBuilder(host->GetDevice()).SetSize(data.size()).Build();
        staging->Copy(data.data(), data.size());

        ComputeCommand command;
        command.record = [staging, target = mStorage->buffer,
                          offset](const vk::CommandBuffer cmd) {
            cmd.copyBuffer(staging->Get(), target->Get(),
                           vk::BufferCopy(0, offset, staging->GetSize()));
        };
        host->Enqueue(ComputeStage::BeforeRendering, std::move(command));
    }

    void ComputeRawBuffer::ReadBytes(const std::span<std::byte> destination,
                                     const std::size_t          offset) const
    {
        CheckRange(SizeBytes(), offset, destination.size());
        if (destination.empty())
            return;

        const auto host = ComputeHost::Lock(mStorage->host);
        EnqueueReadback(
            *host, mStorage->buffer, offset, destination.size(),
            [destination](const auto bytes) {
                std::memcpy(destination.data(), bytes.data(), bytes.size());
            });
        host->Flush();
    }

    void ComputeRawBuffer::ReadAsyncBytes(
        std::function<void(std::span<const std::byte>)> callback) const
    {
        if (!callback)
            throw std::invalid_argument("Missing compute read callback");

        const auto host = ComputeHost::Lock(mStorage->host);
        EnqueueReadback(*host, mStorage->buffer, 0, SizeBytes(),
                        std::move(callback));
    }
} // namespace FREYA_NAMESPACE
