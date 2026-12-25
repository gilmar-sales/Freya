#include "Freya/Compute/ComputeBindings.hpp"

#include <stdexcept>

namespace FREYA_NAMESPACE
{
    ComputeShader::ComputeShader(const skr::Arc<ComputeProgram>& program,
                                 const ComputeStage              stage) :
        mImpl(std::make_unique<Impl>(ComputeBindings(program), stage))
    {
    }

    ComputeShader::~ComputeShader() = default;

    skr::Arc<ComputeShader> ComputeShader::CreateBindings() const
    {
        return skr::MakeArc<ComputeShader>(
            mImpl->bindings.Program(), mImpl->stage);
    }

    void ComputeShader::Bind(const std::uint32_t               binding,
                             const skr::Arc<ComputeRawBuffer>& buffer)
    {
        if (!buffer)
            throw std::invalid_argument("Missing compute buffer");
        mImpl->bindings.Bind(binding, *buffer);
    }

    void ComputeShader::Bind(const std::uint32_t           binding,
                             const skr::Arc<ComputeImage>& image)
    {
        if (!image)
            throw std::invalid_argument("Missing compute image");
        mImpl->bindings.Bind(binding, *image);
    }

    void ComputeShader::SetConstantsBytes(const std::span<const std::byte> data)
    {
        mImpl->bindings.SetConstants(data);
    }

    void ComputeShader::Dispatch(const std::uint32_t x, const std::uint32_t y,
                                 const std::uint32_t z) const
    {
        const auto host = ComputeHost::Lock(mImpl->bindings.Program()->host);
        host->Enqueue(mImpl->stage, mImpl->bindings.Dispatch(x, y, z));
    }

    void ComputeShader::DispatchThreads(const std::uint32_t x,
                                        const std::uint32_t y,
                                        const std::uint32_t z) const
    {
        const auto host = ComputeHost::Lock(mImpl->bindings.Program()->host);
        host->Enqueue(mImpl->stage, mImpl->bindings.DispatchThreads(x, y, z));
    }

    void ComputeShader::DispatchIndirect(
        const skr::Arc<ComputeRawBuffer>& args) const
    {
        if (!args)
            throw std::invalid_argument("Missing indirect arguments");
        const auto host = ComputeHost::Lock(mImpl->bindings.Program()->host);
        host->Enqueue(mImpl->stage, mImpl->bindings.DispatchIndirect(*args));
    }
} // namespace FREYA_NAMESPACE
