#include "Freya/Builders/CommandPoolBuilder.hpp"

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"

namespace FREYA_NAMESPACE
{

    skr::Arc<CommandPool> CommandPoolBuilder::Build()
    {
        const auto queueFamilyIndices = mDevice->GetQueueFamilyIndices();

        const auto commandPoolCreateInfo =
            vk::CommandPoolCreateInfo()
                .setQueueFamilyIndex(queueFamilyIndices.graphicsFamily.value())
                .setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer);

        auto commandPool =
            mDevice->Get().createCommandPool(commandPoolCreateInfo);

        assert(commandPool && "Failed to create command pool");

        const auto allocInfo =
            vk::CommandBufferAllocateInfo()
                .setCommandPool(commandPool)
                .setLevel(vk::CommandBufferLevel::ePrimary)
                .setCommandBufferCount(mCount);

        auto commandBuffers = mDevice->Get().allocateCommandBuffers(allocInfo);

        assert(!commandBuffers.empty() && "Failed to allocate command buffers");

        return skr::MakeArc<CommandPool>(mDevice, commandPool, commandBuffers);
    }

} // namespace FREYA_NAMESPACE