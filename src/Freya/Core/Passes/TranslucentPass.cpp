#include "Freya/Core/Passes/TranslucentPass.hpp"

#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"

#include "Freya/Math/Math.hpp"
#include <array>
#include <cstring>
namespace FREYA_NAMESPACE
{
    TranslucentPass::TranslucentPass(
        const skr::Arc<Device>&                      device,
        const skr::Arc<WindowOptions>&               freyaOptions,
        const skr::Arc<MaterialDescriptorResources>& materialResources,
        const skr::Arc<BoneMatrixResources>&         boneResources,
        const skr::Arc<LightService>&                lightService,
        const skr::Arc<IBLService>&                  iblService,
        const vk::RenderPass                         accumulateRenderPass,
        const vk::RenderPass                         resolveRenderPass,
        const vk::PipelineLayout                     accumulateLayout,
        const vk::PipelineLayout                     resolveLayout,
        const vk::Pipeline                           accumulatePipeline,
        const vk::Pipeline                           resolvePipeline,
        const skr::Arc<Buffer>&                      uniformBuffer,
        const vk::DescriptorSetLayout                cameraSetLayout,
        const vk::DescriptorPool                     cameraDescriptorPool,
        const std::vector<vk::DescriptorSet>&        cameraSets,
        const vk::DescriptorSetLayout                glassSetLayout,
        const vk::DescriptorPool                     glassDescriptorPool,
        const std::vector<vk::DescriptorSet>&        glassSets,
        const vk::DescriptorSetLayout                resolveSetLayout,
        const vk::DescriptorPool                     resolveDescriptorPool,
        const std::vector<vk::DescriptorSet>&        resolveSets,
        std::vector<skr::Arc<Image>>                 oitAccum,
        std::vector<skr::Arc<Image>>                 oitReveal,
        std::vector<skr::Arc<Image>>                 sceneWithTranslucency,
        std::vector<skr::Arc<Image>>                 reactiveMask,
        std::vector<skr::Arc<Image>>                 oitVelocityAccum,
        std::vector<skr::Arc<Image>>                 translucentVelocity,
        std::vector<skr::Arc<Image>>                 transparencyComposition,
        std::vector<vk::Framebuffer>                 accumulateFramebuffers,
        std::vector<vk::Framebuffer>                 resolveFramebuffers,
        std::vector<skr::Arc<Image>>                 opaqueMips,
        std::vector<skr::Arc<Image>> background, const vk::Sampler sampler,
        const vk::Format depthFormat, const vk::Extent2D extent) :
        mDevice(device), mWindowOptions(freyaOptions),
        mMaterialResources(materialResources), mBoneResources(boneResources),
        mLightService(lightService), mIblService(iblService),
        mAccumulateRenderPass(accumulateRenderPass),
        mResolveRenderPass(resolveRenderPass),
        mAccumulateLayout(accumulateLayout), mResolveLayout(resolveLayout),
        mAccumulatePipeline(accumulatePipeline),
        mResolvePipeline(resolvePipeline), mUniformBuffer(uniformBuffer),
        mCameraSetLayout(cameraSetLayout),
        mCameraDescriptorPool(cameraDescriptorPool), mCameraSets(cameraSets),
        mGlassSetLayout(glassSetLayout),
        mGlassDescriptorPool(glassDescriptorPool), mGlassSets(glassSets),
        mResolveSetLayout(resolveSetLayout),
        mResolveDescriptorPool(resolveDescriptorPool),
        mResolveSets(resolveSets), mOitAccum(std::move(oitAccum)),
        mOitReveal(std::move(oitReveal)),
        mSceneWithTranslucency(std::move(sceneWithTranslucency)),
        mReactiveMask(std::move(reactiveMask)),
        mOitVelocityAccum(std::move(oitVelocityAccum)),
        mTranslucentVelocity(std::move(translucentVelocity)),
        mTransparencyComposition(std::move(transparencyComposition)),
        mAccumulateFramebuffers(std::move(accumulateFramebuffers)),
        mResolveFramebuffers(std::move(resolveFramebuffers)), mSampler(sampler),
        mDepthFormat(depthFormat), mExtent(extent),
        mOpaqueMips(std::move(opaqueMips)), mBackground(std::move(background)),
        mBackgroundWritten(mBackground.size(), false),
        mBoundOpaqueViews(resolveSets.size())
    {
    }

    TranslucentPass::~TranslucentPass()
    {
        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        for (auto fb : mAccumulateFramebuffers)
            vkDevice.destroyFramebuffer(fb);
        for (auto fb : mResolveFramebuffers)
            vkDevice.destroyFramebuffer(fb);
        vkDevice.destroyPipeline(mAccumulatePipeline);
        vkDevice.destroyPipeline(mResolvePipeline);
        vkDevice.destroyPipelineLayout(mAccumulateLayout);
        vkDevice.destroyPipelineLayout(mResolveLayout);
        vkDevice.destroyRenderPass(mAccumulateRenderPass);
        vkDevice.destroyRenderPass(mResolveRenderPass);
        vkDevice.destroyDescriptorPool(mCameraDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mCameraSetLayout);
        vkDevice.destroyDescriptorPool(mGlassDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mGlassSetLayout);
        vkDevice.destroyDescriptorPool(mResolveDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mResolveSetLayout);
        vkDevice.destroySampler(mSampler);

        mOitAccum.clear();
        mOitReveal.clear();
        mSceneWithTranslucency.clear();
        mReactiveMask.clear();
        mOitVelocityAccum.clear();
        mTranslucentVelocity.clear();
        mTransparencyComposition.clear();
        mOpaqueMips.clear();
        mBackground.clear();
        mUniformBuffer.reset();
        mMaterialResources.reset();
        mBoneResources.reset();
        mLightService.reset();
        mIblService.reset();
    }

    void TranslucentPass::UpdateProjection(
        const ProjectionUniformBuffer& buffer,
        const std::uint32_t            frameIndex) const
    {
        auto upload              = buffer;
        upload.invViewProjection = Inverse(buffer.projection * buffer.view);
        const auto offset        = frameIndex * sizeof(ProjectionUniformBuffer);
        mUniformBuffer->Copy(&upload, sizeof(ProjectionUniformBuffer), offset);
    }

    void TranslucentPass::buildOpaqueMips(const vk::CommandBuffer commands,
                                          Image& source, Image& target) const
    {
        using Layout = vk::ImageLayout;
        using Stage  = vk::PipelineStageFlagBits;
        using Access = vk::AccessFlagBits;

        const auto barrier = [&](const vk::Image image, const std::uint32_t mip,
                                 const std::uint32_t count, const Layout from,
                                 const Layout to) {
            commands.pipelineBarrier(
                Stage::eAllCommands, Stage::eAllCommands, {}, {}, {},
                vk::ImageMemoryBarrier()
                    .setImage(image)
                    .setOldLayout(from)
                    .setNewLayout(to)
                    .setSrcAccessMask(Access::eMemoryWrite)
                    .setDstAccessMask(
                        Access::eMemoryRead | Access::eMemoryWrite)
                    .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setSubresourceRange(vk::ImageSubresourceRange(
                        vk::ImageAspectFlagBits::eColor, mip, count, 0, 1)));
        };
        const auto blit = [&](const vk::Image from, const std::uint32_t fromMip,
                              const vk::Extent2D fromSize, const vk::Image to,
                              const std::uint32_t toMip,
                              const vk::Extent2D  toSize) {
            const auto corner = [](const vk::Extent2D size) {
                return std::array {
                    vk::Offset3D(0, 0, 0),
                    vk::Offset3D(static_cast<std::int32_t>(size.width),
                                 static_cast<std::int32_t>(size.height), 1)
                };
            };
            const auto layers = [](const std::uint32_t mip) {
                return vk::ImageSubresourceLayers(
                    vk::ImageAspectFlagBits::eColor, mip, 0, 1);
            };
            commands.blitImage(from, Layout::eTransferSrcOptimal, to,
                               Layout::eTransferDstOptimal,
                               vk::ImageBlit(layers(fromMip), corner(fromSize),
                                             layers(toMip), corner(toSize)),
                               vk::Filter::eLinear);
        };

        const auto mips = target.GetMipLevels();
        barrier(source.GetImage(), 0, 1, Layout::eShaderReadOnlyOptimal,
                Layout::eTransferSrcOptimal);
        barrier(target.GetImage(), 0, mips, Layout::eUndefined,
                Layout::eTransferDstOptimal);
        blit(source.GetImage(), 0, mExtent, target.GetImage(), 0, mExtent);

        auto size = mExtent;
        for (std::uint32_t mip = 1; mip < mips; ++mip)
        {
            const vk::Extent2D next { std::max(size.width / 2, 1u),
                                      std::max(size.height / 2, 1u) };
            barrier(target.GetImage(), mip - 1, 1, Layout::eTransferDstOptimal,
                    Layout::eTransferSrcOptimal);
            blit(target.GetImage(), mip - 1, size, target.GetImage(), mip,
                 next);
            size = next;
        }
        if (mips > 1)
            barrier(target.GetImage(), 0, mips - 1, Layout::eTransferSrcOptimal,
                    Layout::eShaderReadOnlyOptimal);
        barrier(target.GetImage(), mips - 1, 1, Layout::eTransferDstOptimal,
                Layout::eShaderReadOnlyOptimal);
        barrier(source.GetImage(), 0, 1, Layout::eTransferSrcOptimal,
                Layout::eShaderReadOnlyOptimal);
    }

    void TranslucentPass::BeginAccumulate(
        const skr::Arc<CommandPool>& commandPool,
        const skr::Arc<Image>&       opaqueImage,
        const std::uint32_t          frameIndex) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::Translucent);

        if (frameIndex >= mAccumulateFramebuffers.size())
            return;

        if (opaqueImage && frameIndex < mOpaqueMips.size())
            buildOpaqueMips(commandBuffer, *opaqueImage,
                            *mOpaqueMips[frameIndex]);

        auto clears = std::array {
            vk::ClearValue().setColor(
                vk::ClearColorValue(std::array { 0.f, 0.f, 0.f, 0.f })),
            vk::ClearValue().setColor(
                vk::ClearColorValue(std::array { 1.f, 0.f, 0.f, 0.f })),
            vk::ClearValue().setColor(
                vk::ClearColorValue(std::array { 0.f, 0.f, 0.f, 0.f })),
            // White: a back face letting everything through, i.e. nothing.
            vk::ClearValue().setColor(
                vk::ClearColorValue(std::array { 1.f, 1.f, 1.f, 1.f })),
            vk::ClearValue().setDepthStencil(
                vk::ClearDepthStencilValue().setDepth(0.f)),
        };

        mBackgroundWritten[frameIndex] = true;

        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(mAccumulateRenderPass)
                .setFramebuffer(mAccumulateFramebuffers[frameIndex])
                .setRenderArea(
                    vk::Rect2D().setOffset({ 0, 0 }).setExtent(mExtent))
                .setClearValues(clears),
            vk::SubpassContents::eInline);

        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eGraphics, mAccumulatePipeline);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mAccumulateLayout, 0, 1,
            &mCameraSets[frameIndex], 0, nullptr);

        if (mLightService)
        {
            auto lightSet = LightServiceGpu::Set(*mLightService, frameIndex);
            commandBuffer.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, mAccumulateLayout, 2, 1,
                &lightSet, 0, nullptr);
        }

        if (mBoneResources)
        {
            auto boneSet = mBoneResources->GetSet(frameIndex);
            commandBuffer.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, mAccumulateLayout, 3, 1,
                &boneSet, 0, nullptr);
        }

        if (frameIndex < mGlassSets.size())
        {
            commandBuffer.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, mAccumulateLayout, 4, 1,
                &mGlassSets[frameIndex], 0, nullptr);
        }
    }

    void TranslucentPass::EndAccumulate(
        const skr::Arc<CommandPool>& commandPool) const
    {
        commandPool->GetCommandBuffer().endRenderPass();
    }

    void TranslucentPass::Resolve(const skr::Arc<CommandPool>& commandPool,
                                  const skr::Arc<Image>&       opaqueImage,
                                  const std::uint32_t          frameIndex) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        if (frameIndex >= mResolveSets.size() ||
            frameIndex >= mResolveFramebuffers.size())
            return;

        const auto opaqueView = opaqueImage->GetImageView();
        if (mBoundOpaqueViews[frameIndex] != opaqueView)
        {
            mBoundOpaqueViews[frameIndex] = opaqueView;
            auto opaqueInfo =
                vk::DescriptorImageInfo()
                    .setSampler(mSampler)
                    .setImageView(opaqueView)
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
            auto writer =
                vk::WriteDescriptorSet()
                    .setDstSet(mResolveSets[frameIndex])
                    .setDstBinding(0)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(opaqueInfo);
            mDevice->Get().updateDescriptorSets(1, &writer, 0, nullptr);
        }

        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(mResolveRenderPass)
                .setFramebuffer(mResolveFramebuffers[frameIndex])
                .setRenderArea(
                    vk::Rect2D().setOffset({ 0, 0 }).setExtent(mExtent))
                .setClearValueCount(0),
            vk::SubpassContents::eInline);

        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eGraphics, mResolvePipeline);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mResolveLayout, 0, 1,
            &mResolveSets[frameIndex], 0, nullptr);
        commandBuffer.draw(3, 1, 0, 0);
        commandBuffer.endRenderPass();

        mDevice->EndDebugLabel(commandBuffer);
    }

} // namespace FREYA_NAMESPACE
