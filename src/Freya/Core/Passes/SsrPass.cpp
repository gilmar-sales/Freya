#include "Freya/Core/Passes/SsrPass.hpp"

#include "Freya/Core/Vulkan/DebugLabels.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
    namespace
    {
        vk::ImageSubresourceRange ColorRange()
        {
            return vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setBaseMipLevel(0)
                .setLevelCount(1)
                .setBaseArrayLayer(0)
                .setLayerCount(1);
        }

        vk::ImageMemoryBarrier ImageBarrier(const vk::Image       image,
                                            const vk::ImageLayout oldLayout,
                                            const vk::ImageLayout newLayout,
                                            const vk::AccessFlags srcAccess,
                                            const vk::AccessFlags dstAccess)
        {
            return vk::ImageMemoryBarrier()
                .setOldLayout(oldLayout)
                .setNewLayout(newLayout)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(image)
                .setSubresourceRange(ColorRange())
                .setSrcAccessMask(srcAccess)
                .setDstAccessMask(dstAccess);
        }
    } // namespace

    SsrPass::SsrPass(const skr::Arc<Device>& device, SsrResources resources,
                     vk::Extent2D renderExtent, vk::Extent2D traceExtent) :
        mDevice(device), mResources(std::move(resources)),
        mRenderExtent(renderExtent), mTraceExtent(traceExtent)
    {
    }

    SsrPass::~SsrPass()
    {
        mDevice->WaitIdle();
        mResources.traceImages.clear();
        mResources.sceneImages.clear();

        auto& vkDevice = mDevice->Get();
        for (auto framebuffer : mResources.applyFramebuffers)
            vkDevice.destroyFramebuffer(framebuffer);
        vkDevice.destroySampler(mResources.sampler);
        vkDevice.destroyDescriptorPool(mResources.descriptorPool);
        vkDevice.destroyDescriptorSetLayout(mResources.traceSetLayout);
        vkDevice.destroyDescriptorSetLayout(mResources.applySetLayout);
        vkDevice.destroyPipeline(mResources.traceCompute);
        vkDevice.destroyPipelineLayout(mResources.traceLayout);
        vkDevice.destroyPipeline(mResources.applyPipeline);
        vkDevice.destroyPipeline(mResources.applyRawPipeline);
        vkDevice.destroyPipelineLayout(mResources.applyLayout);
        vkDevice.destroyRenderPass(mResources.applyRenderPass);
    }

    void SsrPass::Execute(const skr::Arc<CommandPool>& commandPool,
                          const std::uint32_t          frameIndex,
                          const vk::DescriptorSet      lightingSet,
                          SsrPushConstants params, const bool rawView)
    {
        if (frameIndex >= mResources.traceSets.size() || !commandPool)
            return;

        params.outWidth  = mTraceExtent.width;
        params.outHeight = mTraceExtent.height;

        auto       commandBuffer = commandPool->GetCommandBuffer();
        const auto traceImage = mResources.traceImages[frameIndex]->GetImage();
        const auto sceneImage = mResources.sceneImages[frameIndex]->GetImage();

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::Ssr);

        // The lighting pass wrote the scene as a colour attachment and left it
        // ShaderReadOnly. The trace reads it, so those writes come first.
        const auto sceneWritesDone =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
        const auto traceInit = ImageBarrier(
            traceImage, vk::ImageLayout::eUndefined, vk::ImageLayout::eGeneral,
            {}, vk::AccessFlagBits::eShaderWrite);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eColorAttachmentOutput,
            vk::PipelineStageFlagBits::eComputeShader, {}, sceneWritesDone,
            nullptr, traceInit);

        const auto sets =
            std::array { lightingSet, mResources.traceSets[frameIndex] };
        commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute,
                                   mResources.traceCompute);
        commandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                         mResources.traceLayout, 0, sets, {});
        commandBuffer.pushConstants(
            mResources.traceLayout, vk::ShaderStageFlagBits::eCompute, 0,
            static_cast<std::uint32_t>(sizeof(SsrPushConstants)), &params);
        commandBuffer.dispatch(SsrGroupCount(mTraceExtent.width),
                               SsrGroupCount(mTraceExtent.height), 1);

        // Trace writes are read by the apply fragments. The scene goes back to
        // a colour attachment for the additive blend.
        const auto traceReady = ImageBarrier(
            traceImage, vk::ImageLayout::eGeneral,
            vk::ImageLayout::eShaderReadOnlyOptimal,
            vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eShaderRead);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eFragmentShader, {}, nullptr, nullptr,
            traceReady);

        const auto sceneToAttachment = ImageBarrier(
            sceneImage, vk::ImageLayout::eShaderReadOnlyOptimal,
            vk::ImageLayout::eColorAttachmentOptimal,
            vk::AccessFlagBits::eShaderRead,
            vk::AccessFlagBits::eColorAttachmentRead |
                vk::AccessFlagBits::eColorAttachmentWrite);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eColorAttachmentOutput, {}, nullptr,
            nullptr, sceneToAttachment);

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::SsrApply);

        const auto renderArea = vk::Rect2D({ 0, 0 }, mRenderExtent);
        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(mResources.applyRenderPass)
                .setFramebuffer(mResources.applyFramebuffers[frameIndex])
                .setRenderArea(renderArea),
            vk::SubpassContents::eInline);
        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eGraphics,
            rawView ? mResources.applyRawPipeline : mResources.applyPipeline);
        commandBuffer.setViewport(
            0,
            vk::Viewport(0.0f, 0.0f, static_cast<float>(mRenderExtent.width),
                         static_cast<float>(mRenderExtent.height), 0.0f, 1.0f));
        commandBuffer.setScissor(0, renderArea);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mResources.applyLayout, 0,
            mResources.applySets[frameIndex], {});
        commandBuffer.draw(3, 1, 0, 0);
        commandBuffer.endRenderPass();

        mDevice->EndDebugLabel(commandBuffer);
        mDevice->EndDebugLabel(commandBuffer);
    }
} // namespace FREYA_NAMESPACE
