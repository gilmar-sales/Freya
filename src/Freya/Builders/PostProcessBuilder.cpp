#include "Freya/Builders/PostProcessBuilder.hpp"

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Internal/PostProcessImpl.hpp"

#include <memory>

namespace FREYA_NAMESPACE
{
    PostProcessBuilder::PostProcessBuilder(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mServiceProvider(serviceProvider)
    {
    }

    PostProcessBuilder& PostProcessBuilder::SetName(std::string name)
    {
        mName = std::move(name);
        return *this;
    }

    PostProcessBuilder& PostProcessBuilder::SetFragment(std::string relativeSpv)
    {
        mFragmentRelative = std::move(relativeSpv);
        return *this;
    }

    PostProcessBuilder& PostProcessBuilder::SetVertex(std::string relativeSpv)
    {
        mVertexRelative = std::move(relativeSpv);
        return *this;
    }

    PostProcessBuilder& PostProcessBuilder::SetInputs(
        std::vector<PostProcessInput> inputs)
    {
        mInputs = std::move(inputs);
        return *this;
    }

    PostProcessBuilder& PostProcessBuilder::SetPushConstantSize(
        std::uint32_t size)
    {
        mPushConstantSize = size;
        return *this;
    }

    skr::Arc<PostProcess> PostProcessBuilder::Build()
    {
        if (mFragmentRelative.empty())
            return {};

        auto impl              = std::make_unique<PostProcess::Impl>();
        impl->device           = mServiceProvider->GetService<Device>();
        impl->options          = mServiceProvider->GetService<WindowOptions>();
        impl->serviceProvider  = mServiceProvider;
        impl->name             = mName;
        impl->fragmentRelative = mFragmentRelative;
        impl->vertexRelative   = mVertexRelative;
        impl->inputs           = mInputs;
        impl->pushConstantSize = mPushConstantSize;
        if (impl->inputs.empty())
            impl->inputs.push_back(PostProcessInput::SceneColor);
        if (impl->pushConstantSize > 0)
            impl->pushData.resize(impl->pushConstantSize);

        impl->maskBuffer =
            BufferBuilder(impl->device)
                .SetUsage(BufferUsage::Uniform)
                .SetSize(sizeof(PostProcessMaterialMask))
                .Build();

        auto effect = skr::MakeArc<PostProcess>(std::move(impl));
        return effect;
    }
} // namespace FREYA_NAMESPACE
