#include "Freya/Core/Passes/CompositePass.hpp"
#include "Freya/Math/Math.hpp"

#include <vulkan/vulkan.h>

namespace FREYA_NAMESPACE
{
    CompositePass::CompositePass(
        const skr::Arc<Device>&        device,
        const skr::Arc<WindowOptions>& freyaOptions,
        const skr::Arc<Surface>& surface, vk::RenderPass renderPass,
        vk::PipelineLayout pipelineLayout, vk::Pipeline compositePipeline,
        const std::vector<vk::Framebuffer>&   framebuffers,
        vk::DescriptorPool                    descriptorPool,
        const vk::DescriptorSetLayout         descriptorSetLayout,
        const std::vector<vk::DescriptorSet>& descriptorSets,
        const vk::Sampler cloudSampler, const skr::Arc<Image>& cloudFallback,
        const skr::Arc<Image>& backgroundFallback) :
        mDevice(device), mWindowOptions(freyaOptions), mSurface(surface),
        mRenderPass(renderPass), mPipelineLayout(pipelineLayout),
        mCompositePipeline(compositePipeline), mFramebuffers(framebuffers),
        mDescriptorPool(descriptorPool),
        mDescriptorSetLayout(descriptorSetLayout),
        mDescriptorSets(descriptorSets), mBoundImages(descriptorSets.size()),
        mExposureBuffers(descriptorSets.size()), mCloudSampler(cloudSampler),
        mCloudFallback(cloudFallback), mBoundClouds(descriptorSets.size()),
        mBackgroundFallback(backgroundFallback),
        mBoundBackgrounds(descriptorSets.size())
    {
    }

    CompositePass::~CompositePass()
    {
        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        for (auto& fb : mFramebuffers)
            vkDevice.destroyFramebuffer(fb);

        vkDevice.destroySampler(mCloudSampler);

        vkDevice.destroyPipeline(mCompositePipeline);
        vkDevice.destroyPipelineLayout(mPipelineLayout);
        vkDevice.destroyDescriptorPool(mDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mDescriptorSetLayout);
        vkDevice.destroyRenderPass(mRenderPass);
    }

    void CompositePass::Begin(const skr::Arc<SwapChain>    swapChain,
                              const skr::Arc<CommandPool>& commandPool,
                              const vk::ClearValue&        clearColor,
                              const DebugRegion&           region) const
    {
        auto       commandBuffer = commandPool->GetCommandBuffer();
        const auto imageIndex    = swapChain->GetCurrentImageIndex();

        mDevice->BeginDebugLabel(commandBuffer, region);

        auto clearValues = std::vector<vk::ClearValue> { clearColor };

        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(mRenderPass)
                .setFramebuffer(mFramebuffers[imageIndex])
                .setRenderArea(vk::Rect2D().setOffset({ 0, 0 }).setExtent(
                    swapChain->GetExtent()))
                .setClearValues(clearValues),
            vk::SubpassContents::eInline);
    }

    void CompositePass::Begin(
        const vk::RenderPass renderPass, const vk::Framebuffer framebuffer,
        const vk::Extent2D extent, const skr::Arc<CommandPool>& commandPool,
        const vk::ClearValue& clearColor, const DebugRegion& region) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();
        auto clearValues   = std::vector<vk::ClearValue> { clearColor };

        mDevice->BeginDebugLabel(commandBuffer, region);

        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(renderPass)
                .setFramebuffer(framebuffer)
                .setRenderArea(
                    vk::Rect2D().setOffset({ 0, 0 }).setExtent(extent))
                .setClearValues(clearValues),
            vk::SubpassContents::eInline);
    }

    void CompositePass::BindPipeline(const skr::Arc<CommandPool>& commandPool,
                                     const std::uint32_t frameIndex) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();
        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eGraphics, mCompositePipeline);

        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mPipelineLayout, 0, 1,
            &mDescriptorSets[frameIndex], 0, nullptr);
    }

    void CompositePass::DrawFullscreenTriangle(
        const skr::Arc<CommandPool>& commandPool, const float tonemapHdr,
        float blur, const Vec4* coverageBackground, const bool reverseZ,
        const Vec4* skyBackground) const
    {
        auto        commandBuffer = commandPool->GetCommandBuffer();
        const Vec4* background =
            coverageBackground ? coverageBackground : skyBackground;
        // See useCoverage in composing.frag.
        float mode = 0.0f;
        if (background)
            mode =
                (coverageBackground ? 1.0f : 3.0f) + (reverseZ ? 1.0f : 0.0f);
        // Mirrors composing.frag: the vec4 comes first (16-byte aligned).
        struct Push
        {
            float background[4];
            float tonemapHdr;
            float bloomStrength;
            float fxaaEnabled;
            float sceneBlur;
            float useCoverage;
        } push { { background ? background->x : 0.f,
                   background ? background->y : 0.f,
                   background ? background->z : 0.f,
                   background ? background->w : 0.f },
                 // 0 = passthrough, else 1 + the Tonemapper.
                 tonemapHdr > 0.5f
                     ? 1.0f + static_cast<float>(mWindowOptions->tonemapper)
                     : 0.0f,
                 // Debug output has no bloom; bloom stage is skipped too.
                 IsDeferredDebugActive(mWindowOptions->deferredDebugView)
                     ? 0.f
                     : mWindowOptions->bloomStrength,
                 HasFlag(mWindowOptions->renderFlags, RenderFlags::Fxaa) &&
                         tonemapHdr > 0.5f
                     ? 1.0f
                     : 0.0f,
                 blur,
                 mode };
        commandBuffer.pushConstants(
            mPipelineLayout, vk::ShaderStageFlagBits::eFragment, 0,
            sizeof(Push), &push);
        commandBuffer.draw(3, 1, 0, 0);
    }

    void CompositePass::End(const skr::Arc<CommandPool> commandPool) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();
        commandBuffer.endRenderPass();
        mDevice->EndDebugLabel(commandBuffer);
    }

    void CompositePass::UpdateDescriptorSet(
        const std::uint32_t frameIndex, const skr::Arc<Image>& sceneImage,
        const skr::Arc<Image>& bloomImage, vk::Sampler sampler,
        const skr::Arc<Image>& depthImage, vk::Sampler depthSampler)
    {
        if (frameIndex >= mBoundImages.size())
            return;

        const auto sceneView = sceneImage->GetImageView();
        const auto bloomView = bloomImage->GetImageView();
        // Callers that never read depth (the window composite) get the scene
        // image as a valid placeholder: every statically used binding must
        // hold a descriptor.
        const bool hasDepth = depthImage != nullptr;
        const auto depthView =
            hasDepth ? depthImage->GetImageView() : sceneView;
        const auto depthSmp = hasDepth && depthSampler ? depthSampler : sampler;

        auto& bound = mBoundImages[frameIndex];
        if (bound.scene == sceneView && bound.bloom == bloomView &&
            bound.depth == depthView && bound.sampler == sampler &&
            bound.depthSampler == depthSmp)
        {
            return;
        }

        bound.scene        = sceneView;
        bound.bloom        = bloomView;
        bound.depth        = depthView;
        bound.sampler      = sampler;
        bound.depthSampler = depthSmp;

        auto depthInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(
                    hasDepth ? vk::ImageLayout::eDepthStencilReadOnlyOptimal
                             : vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(depthView)
                .setSampler(depthSmp);

        auto sceneInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(sceneView)
                .setSampler(sampler);

        auto bloomInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(bloomView)
                .setSampler(sampler);

        auto writes = std::array {
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(sceneInfo),
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(1)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(bloomInfo),
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(3)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(depthInfo),
        };

        mDevice->Get().updateDescriptorSets(
            static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }

    void CompositePass::SetExposureBuffer(const std::uint32_t     frameIndex,
                                          const skr::Arc<Buffer>& exposure)
    {
        if (frameIndex >= mExposureBuffers.size() || !exposure)
            return;

        mExposureBuffers[frameIndex] = exposure;

        auto info = vk::DescriptorBufferInfo()
                        .setBuffer(exposure->Get())
                        .setOffset(0)
                        .setRange(VK_WHOLE_SIZE);

        auto write =
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(2)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(info);

        mDevice->Get().updateDescriptorSets(write, nullptr);
    }

    void CompositePass::SetSkyBuffer(const std::uint32_t     frameIndex,
                                     const skr::Arc<Buffer>& sky)
    {
        if (frameIndex >= mDescriptorSets.size() || !sky)
            return;

        mSkyBuffers.resize(mDescriptorSets.size());
        mSkyBuffers[frameIndex] = sky;

        auto info = vk::DescriptorBufferInfo()
                        .setBuffer(sky->Get())
                        .setOffset(0)
                        .setRange(VK_WHOLE_SIZE);

        auto write =
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(4)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(info);

        mDevice->Get().updateDescriptorSets(write, nullptr);
    }

    void CompositePass::UpdateSky(const std::uint32_t frameIndex,
                                  const SkyUniforms&  sky)
    {
        if (frameIndex >= mSkyBuffers.size() || !mSkyBuffers[frameIndex])
            return;

        mSkyBuffers[frameIndex]->Copy(&sky, sizeof(SkyUniforms));
    }

    void CompositePass::SetCloudImage(const std::uint32_t    frameIndex,
                                      const skr::Arc<Image>& cloud)
    {
        if (frameIndex >= mBoundClouds.size() || !mCloudFallback)
            return;

        // Outputs of the CloudPass are GENERAL; the fallback is read-only.
        const auto& image  = cloud ? cloud : mCloudFallback;
        const auto  layout = cloud ? vk::ImageLayout::eGeneral
                                   : vk::ImageLayout::eShaderReadOnlyOptimal;
        const auto  view   = image->GetImageView();

        auto& bound = mBoundClouds[frameIndex];
        if (bound.view == view && bound.layout == layout)
            return;

        bound.view   = view;
        bound.layout = layout;
        bound.image  = image;

        const auto info =
            vk::DescriptorImageInfo()
                .setImageLayout(layout)
                .setImageView(view)
                .setSampler(mCloudSampler);
        const auto write =
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(5)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(info);
        mDevice->Get().updateDescriptorSets(write, nullptr);
    }

    void CompositePass::SetBackgroundShare(const std::uint32_t    frameIndex,
                                           const skr::Arc<Image>& share)
    {
        if (frameIndex >= mBoundBackgrounds.size() || !mBackgroundFallback)
            return;

        const auto& image = share ? share : mBackgroundFallback;
        if (mBoundBackgrounds[frameIndex] == image)
            return;
        // Holds the image so the view stays valid.
        mBoundBackgrounds[frameIndex] = image;

        const auto info =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(image->GetImageView())
                .setSampler(mCloudSampler); // only texelFetch reads it
        const auto write =
            vk::WriteDescriptorSet()
                .setDstSet(mDescriptorSets[frameIndex])
                .setDstBinding(6)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(info);
        mDevice->Get().updateDescriptorSets(write, nullptr);
    }
} // namespace FREYA_NAMESPACE
