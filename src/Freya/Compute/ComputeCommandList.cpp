#include "Freya/Compute/ComputeBindings.hpp"

#include <stdexcept>

namespace FREYA_NAMESPACE
{
    struct ComputeCommandList::Impl
    {
        skr::WeakArc<ComputeHost> host;
        ComputeCommands           commands;
    };

    ComputeCommandList::ComputeCommandList(const skr::Arc<ComputeHost>& host) :
        mImpl(std::make_unique<Impl>(host))
    {
    }

    ComputeCommandList::~ComputeCommandList() = default;

    ComputeCommandList::ComputeCommandList(ComputeCommandList&&) noexcept =
        default;

    void ComputeCommandList::Dispatch(
        const skr::Arc<ComputeShader>& shader, const std::uint32_t x,
        const std::uint32_t y, const std::uint32_t z)
    {
        if (!shader)
            throw std::invalid_argument("Missing compute shader");
        mImpl->commands.push_back(shader->mImpl->bindings.Dispatch(x, y, z));
    }

    void ComputeCommandList::DispatchThreads(
        const skr::Arc<ComputeShader>& shader, const std::uint32_t x,
        const std::uint32_t y, const std::uint32_t z)
    {
        if (!shader)
            throw std::invalid_argument("Missing compute shader");
        mImpl->commands.push_back(
            shader->mImpl->bindings.DispatchThreads(x, y, z));
    }

    void ComputeCommandList::DispatchIndirect(
        const skr::Arc<ComputeShader>&    shader,
        const skr::Arc<ComputeRawBuffer>& args)
    {
        if (!shader || !args)
            throw std::invalid_argument("Missing shader or indirect arguments");
        mImpl->commands.push_back(
            shader->mImpl->bindings.DispatchIndirect(*args));
    }

    void ComputeCommandList::Submit(const ComputeStage stage)
    {
        ComputeHost::Lock(mImpl->host)
            ->Enqueue(stage, std::exchange(mImpl->commands, {}));
    }
} // namespace FREYA_NAMESPACE
