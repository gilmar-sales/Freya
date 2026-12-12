#include "Freya/Core/Passes/MotionBlurPass.hpp"

#include <array>
#include <utility>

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

        vk::ImageSubresourceLayers ColorLayers()
        {
            return vk::ImageSubresourceLayers()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setMipLevel(0)
                .setBaseArrayLayer(0)
                .setLayerCount(1);
        }
    } // namespace

    MotionBlurPass::MotionBlurPass(
        const skr::Arc<Device>&        device,
        vk::Extent2D                   extent,
        vk::RenderPass                 renderPass,
        vk::PipelineLayout             pipelineLayout,
        vk::Pipeline                   pipeline,
        vk::DescriptorSetLayout        setLayout,
        vk::DescriptorPool             descriptorPool,
        std::vector<vk::DescriptorSet> sets,
        std::vector<skr::Arc<Image>>   copyImages,
        vk::Sampler                    linearSampler,
        vk::Sampler                    nearestSampler) :
        mDevice(device), mExtent(extent), mRenderPass(renderPass),
        mPipelineLayout(pipelineLayout), mPipeline(pipeline),
        mSetLayout(setLayout), mDescriptorPool(descriptorPool),
        mSets(std::move(sets)), mCopyImages(std::move(copyImages)),
        mLinearSampler(linearSampler), mNearestSampler(nearestSampler),
        mFramebuffers(mSets.size(), vk::Framebuffer {}),
        mFramebufferViews(mSets.size(), vk::ImageView {})
    {
    }

    MotionBlurPass::~MotionBlurPass()
    {
        if (!mDevice)
            return;

        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        for (auto framebuffer : mFramebuffers)
        {
            if (framebuffer)
                vkDevice.destroyFramebuffer(framebuffer);
        }
        vkDevice.destroyPipeline(mPipeline);
        vkDevice.destroyPipelineLayout(mPipelineLayout);
        vkDevice.destroyRenderPass(mRenderPass);
        // Frees the descriptor sets allocated from it.
        vkDevice.destroyDescriptorPool(mDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mSetLayout);
        vkDevice.destroySampler(mLinearSampler);
        vkDevice.destroySampler(mNearestSampler);
    }

    void MotionBlurPass::ensureFramebuffer(const std::uint32_t slot,
                                           const skr::Arc<Image>& scene)
    {
        const auto view = scene->GetImageView();
        if (mFramebuffers[slot] && mFramebufferViews[slot] == view)
            return;

        auto& vkDevice = mDevice->Get();
        if (mFramebuffers[slot])
            vkDevice.destroyFramebuffer(mFramebuffers[slot]);

        const auto framebufferInfo = vk::FramebufferCreateInfo()
                                         .setRenderPass(mRenderPass)
                                         .setAttachmentCount(1)
                                         .setPAttachments(&view)
                                         .setWidth(mExtent.width)
                                         .setHeight(mExtent.height)
                                         .setLayers(1);
        mFramebuffers[slot]     = vkDevice.createFramebuffer(framebufferInfo);
        mFramebufferViews[slot] = view;
    }

    void MotionBlurPass::Apply(const skr::Arc<CommandPool>& commandPool,
                               const std::uint32_t          frameIndex,
                               const skr::Arc<Image>&       scene,
                               const skr::Arc<Image>&       velocity,
                               const MotionBlurParams&      params)
    {
        const auto slot = static_cast<std::uint32_t>(frameIndex % mSets.size());
        const auto& copy = mCopyImages[slot];
        ensureFramebuffer(slot, scene);

        // The velocity image of this frame is bound at binding 1. The frame
        // slot's fence guarantees the previous use of this set has finished.
        const auto velocityInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(velocity->GetImageView())
                .setSampler(mNearestSampler);
        mDevice->Get().updateDescriptorSets(
            vk::WriteDescriptorSet()
                .setDstSet(mSets[slot])
                .setDstBinding(1)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(velocityInfo),
            nullptr);

        auto& cmd = commandPool->GetCommandBuffer();

        // 1. Scene (colour attachment) -> transfer source; copy target ->
        //    transfer destination. Nothing is read from the copy yet.
        const std::array toTransfer = {
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eColorAttachmentOptimal)
                .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(scene->GetImage())
                .setSubresourceRange(ColorRange()),
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eUndefined)
                .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eNone)
                .setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(copy->GetImage())
                .setSubresourceRange(ColorRange()),
        };
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                vk::PipelineStageFlagBits::eTopOfPipe,
                            vk::PipelineStageFlagBits::eTransfer, {}, {}, {},
                            toTransfer);

        // 2. Copy the scene into the scratch image.
        const auto region = vk::ImageCopy()
                                .setSrcSubresource(ColorLayers())
                                .setDstSubresource(ColorLayers())
                                .setExtent(vk::Extent3D { mExtent.width,
                                                          mExtent.height, 1 });
        cmd.copyImage(scene->GetImage(),
                      vk::ImageLayout::eTransferSrcOptimal, copy->GetImage(),
                      vk::ImageLayout::eTransferDstOptimal, region);

        // 3. Copy -> shader read (sampled by the blur); scene -> colour
        //    attachment again, so the render pass below can write it.
        const std::array toDraw = {
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eTransferDstOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(copy->GetImage())
                .setSubresourceRange(ColorRange()),
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setNewLayout(vk::ImageLayout::eColorAttachmentOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
                .setDstAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(scene->GetImage())
                .setSubresourceRange(ColorRange()),
        };
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                            vk::PipelineStageFlagBits::eFragmentShader |
                                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                            {}, {}, {}, toDraw);

        // 4. Blur: the whole scene is overwritten, so the load is DontCare.
        const auto viewport = vk::Viewport()
                                  .setX(0.0f)
                                  .setY(0.0f)
                                  .setWidth(static_cast<float>(mExtent.width))
                                  .setHeight(static_cast<float>(mExtent.height))
                                  .setMinDepth(0.0f)
                                  .setMaxDepth(1.0f);
        const auto scissor =
            vk::Rect2D().setOffset({ 0, 0 }).setExtent(mExtent);
        cmd.setViewport(0, 1, &viewport);
        cmd.setScissor(0, 1, &scissor);

        const auto renderPassInfo =
            vk::RenderPassBeginInfo()
                .setRenderPass(mRenderPass)
                .setFramebuffer(mFramebuffers[slot])
                .setRenderArea(vk::Rect2D().setOffset({ 0, 0 }).setExtent(
                    mExtent));
        cmd.beginRenderPass(renderPassInfo, vk::SubpassContents::eInline);
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, mPipeline);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,
                               mPipelineLayout, 0, mSets[slot], {});

        const PushConstants push {
            .texelX    = 1.0f / static_cast<float>(mExtent.width),
            .texelY    = 1.0f / static_cast<float>(mExtent.height),
            .shutter   = params.shutter,
            .maxPixels = params.maxPixels,
            .jitterX   = params.jitterX,
            .jitterY   = params.jitterY,
        };
        cmd.pushConstants(mPipelineLayout, vk::ShaderStageFlagBits::eFragment,
                          0, sizeof(push), &push);
        cmd.draw(3, 1, 0, 0);
        cmd.endRenderPass();
    }
} // namespace FREYA_NAMESPACE
