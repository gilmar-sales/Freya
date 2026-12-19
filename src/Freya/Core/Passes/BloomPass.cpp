#include "Freya/Core/Passes/BloomPass.hpp"

#include <algorithm>

namespace FREYA_NAMESPACE
{
    BloomPass::~BloomPass()
    {
        mDevice->WaitIdle();
        auto& device = mDevice->Get();
        for (const auto& frame : mFrames)
            for (const auto& level : frame.levels)
                device.destroyFramebuffer(level.framebuffer);

        device.destroyDescriptorPool(mDescriptorPool);
        device.destroyDescriptorSetLayout(mDescriptorSetLayout);
        device.destroyPipeline(mThreshold);
        device.destroyPipeline(mDownsample);
        device.destroyPipeline(mUpsample);
        device.destroyPipelineLayout(mPipelineLayout);
        device.destroyRenderPass(mWritePass);
        device.destroyRenderPass(mBlendPass);
        device.destroySampler(mSampler);
    }

    skr::Arc<Image> BloomPass::GetBloomUpImage(std::uint32_t frameIndex) const
    {
        if (frameIndex >= mFrames.size())
            return {};
        return mFrames[frameIndex].levels.front().image;
    }

    void BloomPass::BindImage(vk::DescriptorSet set, vk::ImageView view) const
    {
        const vk::DescriptorImageInfo info(
            mSampler, view, vk::ImageLayout::eShaderReadOnlyOptimal);
        const auto write =
            vk::WriteDescriptorSet()
                .setDstSet(set)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setImageInfo(info);
        mDevice->Get().updateDescriptorSets(write, nullptr);
    }

    void BloomPass::Record(const skr::Arc<CommandPool>& commandPool,
                           std::uint32_t                frameIndex,
                           const skr::Arc<Image>&       scene)
    {
        auto& frame = mFrames.at(frameIndex);
        if (frame.source != scene->GetImageView())
        {
            frame.source = scene->GetImageView();
            BindImage(frame.scene, frame.source);
        }

        const auto cmd = commandPool->GetCommandBuffer();
        // Full-resolution levels use half the pixel footprint of High.
        // Widen the taps to preserve the spread at the same level count.
        const Push push { mWindowOptions->bloomThreshold,
                          mWindowOptions->bloomExtractScale,
                          std::clamp(mWindowOptions->bloomScatter, 0.f, 1.f),
                          mDivisor == 1 ? 2.f : 1.f };
        mDevice->BeginDebugLabel(cmd, DebugLabel::Bloom);
        cmd.pushConstants(mPipelineLayout, vk::ShaderStageFlagBits::eFragment,
                          0, sizeof(push), &push);

        const auto draw = [&](const Level& target, vk::DescriptorSet source,
                              vk::Pipeline pipeline, vk::RenderPass pass) {
            const vk::Rect2D   area({ 0, 0 }, target.extent);
            const vk::Viewport viewport(
                0.f, 0.f, static_cast<float>(target.extent.width),
                static_cast<float>(target.extent.height), 0.f, 1.f);
            cmd.beginRenderPass(vk::RenderPassBeginInfo()
                                    .setRenderPass(pass)
                                    .setFramebuffer(target.framebuffer)
                                    .setRenderArea(area),
                                vk::SubpassContents::eInline);
            cmd.setViewport(0, viewport);
            cmd.setScissor(0, area);
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,
                                   mPipelineLayout, 0, source, {});
            cmd.draw(3, 1, 0, 0);
            cmd.endRenderPass();
        };

        const auto& levels = frame.levels;
        mDevice->BeginDebugLabel(cmd, DebugLabel::BloomThreshold);
        draw(levels.front(), frame.scene, mThreshold, mWritePass);
        mDevice->EndDebugLabel(cmd);

        mDevice->BeginDebugLabel(cmd, DebugLabel::BloomDownsample);
        for (std::size_t i = 1; i < levels.size(); ++i)
            draw(levels[i], levels[i - 1].sampled, mDownsample, mWritePass);
        mDevice->EndDebugLabel(cmd);

        // Load each finer image and blend in the filtered coarser level.
        // Never sample the image currently bound as the color attachment.
        mDevice->BeginDebugLabel(cmd, DebugLabel::BloomUpsample);
        for (auto i = levels.size() - 1; i > 0; --i)
            draw(levels[i - 1], levels[i].sampled, mUpsample, mBlendPass);
        mDevice->EndDebugLabel(cmd);
        mDevice->EndDebugLabel(cmd);
    }
} // namespace FREYA_NAMESPACE
