#include "Freya/Builders/EngineOptionsBuilder.hpp"

namespace FREYA_NAMESPACE
{
    EngineOptionsBuilder::EngineOptionsBuilder() :
        mEngineOptions(skr::MakeArc<EngineOptions>())
    {
    }

    EngineOptionsBuilder& EngineOptionsBuilder::SetShaderRoot(
        const std::string& shaderRoot)
    {
        mEngineOptions->shaderRoot = shaderRoot;
        return *this;
    }

    EngineOptionsBuilder& EngineOptionsBuilder::SetShaderSourceRoot(
        const std::string& shaderSourceRoot)
    {
        mEngineOptions->shaderSourceRoot = shaderSourceRoot;
        return *this;
    }

    EngineOptionsBuilder& EngineOptionsBuilder::SetShaderHotReload(bool enabled)
    {
        mEngineOptions->shaderHotReload = enabled;
        return *this;
    }

    EngineOptionsBuilder& EngineOptionsBuilder::SetPipelineCacheData(
        std::span<const std::byte> data)
    {
        mEngineOptions->pipelineCacheData.assign(data.begin(), data.end());
        return *this;
    }

    EngineOptionsBuilder& EngineOptionsBuilder::SetPipelineCachePath(
        const std::string& path)
    {
        mEngineOptions->pipelineCachePath = path;
        return *this;
    }

    EngineOptionsBuilder& EngineOptionsBuilder::SetDebugForceDeviceLostFrame(
        const std::uint32_t frame)
    {
        mEngineOptions->debugForceDeviceLostFrame = frame;
        return *this;
    }

    skr::Arc<EngineOptions> EngineOptionsBuilder::Build()
    {
        // Snapshot the window settings made so far: every new window starts
        // from this copy, so windows never share one WindowOptions object.
        const WindowOptions defaults = *WindowOptionsBuilder::Build();
        mEngineOptions->windowDefaultConfigure =
            [defaults](WindowOptionsBuilder& builder) {
                *builder.Build() = defaults;
            };
        return mEngineOptions;
    }
} // namespace FREYA_NAMESPACE
