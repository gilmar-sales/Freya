#include "Freya/Builders/ShaderModuleBuilder.hpp"

#include "Freya/Asset/ShaderLibrary.hpp"
#include "Freya/Core/Vulkan/Device.hpp"

namespace FREYA_NAMESPACE
{
    skr::Arc<ShaderModule> ShaderModuleBuilder::Build() const
    {
        mLogger->LogTrace("Creating shader module with file: {}",
                          mFilePath.data());

        const auto code = mShaderLibrary->Load(mFilePath);

        mLogger->Assert(!code.empty(), "Failed to load shader: {}",
                        mFilePath.data());

        const auto createInfo =
            vk::ShaderModuleCreateInfo()
                .setCodeSize(code.size() * sizeof(std::uint32_t))
                .setPCode(code.data());

        auto shaderModule = mDevice->Get().createShaderModule(createInfo);

        mLogger->Assert(shaderModule, "Failed to create shader module.");

        return skr::MakeArc<ShaderModule>(shaderModule);
    }

} // namespace FREYA_NAMESPACE
