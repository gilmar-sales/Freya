#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ComputeImageBuilder.hpp"
#include "Freya/Compute/ComputeHost.hpp"
#include "Freya/Compute/ComputeResources.hpp"

namespace FREYA_NAMESPACE
{
    ComputeContext::ComputeContext(const skr::Arc<ComputeHost>& host) :
        mHost(host)
    {
    }

    skr::Arc<ComputeShader> ComputeContext::CreateShader(std::string path)
    {
        return CreateShader(ComputeShaderDesc { .shader = std::move(path) });
    }

    skr::Arc<ComputeShader> ComputeContext::CreateShader(ComputeShaderDesc desc)
    {
        auto host = ComputeHost::Lock(mHost);
        return skr::MakeArc<ComputeShader>(host->Program(desc), desc.stage);
    }

    skr::Arc<ComputeRawBuffer> ComputeContext::CreateRawBuffer(
        const std::size_t bytes)
    {
        return skr::MakeArc<ComputeRawBuffer>(allocate(bytes));
    }

    skr::Arc<ComputeRawBuffer::Storage> ComputeContext::allocate(
        const std::size_t bytes)
    {
        if (bytes == 0)
            throw std::invalid_argument("Empty compute buffer");

        const auto host    = ComputeHost::Lock(mHost);
        auto       storage = skr::MakeArc<ComputeRawBuffer::Storage>();
        storage->host      = host;
        storage->buffer =
            BufferBuilder(host->GetDevice())
                .SetUsage(BufferUsage::Compute)
                .SetSize(bytes)
                .SetDeviceLocal()
                .Build();
        return storage;
    }

    skr::Arc<ComputeImage> ComputeContext::CreateImage2D(
        const ComputeImageDesc desc)
    {
        const auto host = ComputeHost::Lock(mHost);
        return host->Adopt(
            ComputeImageBuilder(host->GetDevice(), host->Limits())
                .SetDesc(desc)
                .Build());
    }

    skr::Arc<ComputeImage> ComputeContext::CreateImage3D(
        const ComputeImageDesc desc, const std::uint32_t depth)
    {
        const auto host = ComputeHost::Lock(mHost);
        return host->Adopt(
            ComputeImageBuilder(host->GetDevice(), host->Limits())
                .SetDesc(desc)
                .SetDepth(depth)
                .Build());
    }

    ComputeCommandList ComputeContext::Begin()
    {
        return ComputeCommandList(ComputeHost::Lock(mHost));
    }

    ComputeStats ComputeContext::Stats() const
    {
        return ComputeHost::Lock(mHost)->Stats();
    }

    void ComputeContext::Flush()
    {
        ComputeHost::Lock(mHost)->Flush();
    }
} // namespace FREYA_NAMESPACE
