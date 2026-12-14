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
        mEngineOptions->windowDefaultConfigure =
            [options = this->mWindowOptions](WindowOptionsBuilder& builder) {
                *(builder.mWindowOptions) = *(options);
            };
        return mEngineOptions;
    }
} // namespace FREYA_NAMESPACE
