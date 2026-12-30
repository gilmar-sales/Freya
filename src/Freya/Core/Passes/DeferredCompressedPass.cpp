#include "Freya/Core/Passes/DeferredCompressedPass.hpp"

#include <algorithm>
#include <cmath>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    DeferredCompressedPass::DeferredCompressedPass(
        const skr::Arc<Device>&        device,
        const skr::Arc<WindowOptions>& freyaOptions,
        const skr::Arc<Surface>& surface, const vk::RenderPass renderPass,
        const vk::PipelineLayout                     vertexPipelineLayout,
        const vk::PipelineLayout                     fullscreenPipelineLayout,
        const vk::Pipeline                           depthPrepassPipeline,
        std::vector<vk::Pipeline>                    gbufferTechniques,
        const vk::Pipeline                           lightingPipeline,
        const skr::Arc<Buffer>&                      uniformBuffer,
        const std::vector<vk::DescriptorSetLayout>&  descriptorSetLayouts,
        const std::vector<vk::DescriptorSet>&        descriptorSets,
        const vk::DescriptorPool                     descriptorPool,
        const std::vector<GBufferSlotImages>&        slotImages,
        const std::vector<vk::Framebuffer>&          framebuffers,
        const vk::RenderPass                         lightingRenderPass,
        const std::vector<vk::Framebuffer>&          lightingFramebuffers,
        const vk::DescriptorSetLayout                lightingSetLayout,
        const vk::DescriptorPool                     lightingDescriptorPool,
        const std::vector<vk::DescriptorSet>&        lightingSets,
        const skr::Arc<MaterialDescriptorResources>& materialResources,
        const skr::Arc<BoneMatrixResources>&         boneResources,
        const vk::Sampler gbufferSampler, const vk::Extent2D extent,
        LightCullResources lightCull, EmissiveImageFactory emissiveFactory) :
        mDevice(device), mWindowOptions(freyaOptions), mSurface(surface),
        mRenderPass(renderPass), mVertexPipelineLayout(vertexPipelineLayout),
        mFullscreenPipelineLayout(fullscreenPipelineLayout),
        mUniformBuffer(uniformBuffer),
        mDescriptorSetLayouts(descriptorSetLayouts),
        mDescriptorSets(descriptorSets), mDescriptorPool(descriptorPool),
        mSlotImages(slotImages), mFramebuffers(framebuffers),
        mLightingFramebuffers(lightingFramebuffers), mExtent(extent),
        mLightingRenderPass(lightingRenderPass),
        mLightingSetLayout(lightingSetLayout),
        mLightingDescriptorPool(lightingDescriptorPool),
        mLightingSets(lightingSets), mMaterialResources(materialResources),
        mBoneResources(boneResources), mGbufferSampler(gbufferSampler),
        mBoundSsaoViews(lightingSets.size()),
        mGBufferTechniques(std::move(gbufferTechniques)),
        mLightCull(std::move(lightCull)),
        mCullInvProjection(lightingSets.size(), Mat4(1.0f)),
        mCullPerspective(lightingSets.size(), true)
    {
        mEmissiveFactory            = std::move(emissiveFactory);
        mPipelines[DefDepthPrePass] = depthPrepassPipeline;
        mPipelines[DefGBufferPass] =
            mGBufferTechniques.empty() ? vk::Pipeline {}
                                       : mGBufferTechniques.front();
        mPipelines[DefLightingPass] = lightingPipeline;
    }

    DeferredCompressedPass::~DeferredCompressedPass()
    {
        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        for (auto& fb : mFramebuffers)
            vkDevice.destroyFramebuffer(fb);

        for (auto& fb : mLightingFramebuffers)
            vkDevice.destroyFramebuffer(fb);

        vkDevice.destroyDescriptorPool(mLightingDescriptorPool);
        vkDevice.destroyDescriptorSetLayout(mLightingSetLayout);

        vkDevice.destroyPipeline(mLightCull.pipeline);
        vkDevice.destroyPipelineLayout(mLightCull.pipelineLayout);
        vkDevice.destroyDescriptorPool(mLightCull.descriptorPool);
        vkDevice.destroyDescriptorSetLayout(mLightCull.setLayout);
        mLightCull.tiles.reset();

        vkDevice.destroyDescriptorPool(mDescriptorPool);

        for (const auto& layout : mDescriptorSetLayouts)
            vkDevice.destroyDescriptorSetLayout(layout);

        for (std::size_t i = 1; i < mGBufferTechniques.size(); ++i)
        {
            if (mGBufferTechniques[i])
                vkDevice.destroyPipeline(mGBufferTechniques[i]);
        }
        mGBufferTechniques.clear();

        vkDevice.destroyPipeline(mImpostorPipeline);
        vkDevice.destroyPipelineLayout(mImpostorLayout);
        vkDevice.destroyDescriptorSetLayout(mImpostorSetLayout);
        for (auto& pipeline : mPipelines)
            vkDevice.destroyPipeline(pipeline);

        vkDevice.destroyPipelineLayout(mVertexPipelineLayout);
        vkDevice.destroyPipelineLayout(mFullscreenPipelineLayout);

        vkDevice.destroyRenderPass(mRenderPass);
        vkDevice.destroyRenderPass(mLightingRenderPass);

        vkDevice.destroySampler(mGbufferSampler);

        mEmissiveCopies.clear();
        mSlotImages.clear();
        mMaterialResources.reset();

        mUniformBuffer.reset();
    }

    vk::Pipeline& DeferredCompressedPass::GetPipeline(
        const std::uint32_t subpass)
    {
        return mPipelines[subpass];
    }

    void DeferredCompressedPass::Begin(
        const skr::Arc<SwapChain>    swapChain,
        const skr::Arc<CommandPool>& commandPool) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::DeferredGeometry);

        const std::array<vk::ClearValue, 6> clearValues {
            vk::ClearValue().setDepthStencil(
                vk::ClearDepthStencilValue().setDepth(
                    HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                        ? 0.0f
                        : 1.0f)),
            vk::ClearValue().setColor({ 0.0f, 0.0f, 0.0f, 0.0f }), // albedo
            vk::ClearValue().setColor(
                { 0.5f, 0.5f, 0.5f, 1.0f / 3.0f }), // normal + receiveShadow
            vk::ClearValue().setColor(
                { 0.0f, 0.0f, 0.0f, 0.0f }), // pbr: loadOp DontCare, unused
            vk::ClearValue().setColor({ 0.0f, 0.0f, 0.0f, 0.0f }), // scene HDR
            vk::ClearValue().setColor({ 0.0f, 0.0f, 0.0f, 0.0f }), // velocity
        };

        const auto frameIndex = swapChain->GetCurrentFrameIndex();

        const auto fbIndex =
            !mFramebuffers.empty()
                ? std::min(frameIndex, static_cast<std::uint32_t>(
                                           mFramebuffers.size() - 1u))
                : 0u;

        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(mRenderPass)
                .setFramebuffer(mFramebuffers[fbIndex])
                .setRenderArea(
                    vk::Rect2D().setOffset({ 0, 0 }).setExtent(mExtent))
                .setClearValues(clearValues),
            vk::SubpassContents::eInline);

        mLabelActive              = false;
        mGeometryDescriptorsBound = false;
        mCurrentSubpass           = DefDepthPrePass;
        BindPipeline(DefDepthPrePass, commandPool, frameIndex);
    }

    void DeferredCompressedPass::NextSubpass(
        const skr::Arc<CommandPool>& commandPool) const
    {
        commandPool->GetCommandBuffer().nextSubpass(
            vk::SubpassContents::eInline);
    }

    void DeferredCompressedPass::BindPipeline(
        const std::uint32_t subpass, const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t frameIndex) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        if (mLabelActive)
        {
            mDevice->EndDebugLabel(commandBuffer);
        }

        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eGraphics, mPipelines[subpass]);

        if (subpass != DefLightingPass)
            commandBuffer.setCullMode(vk::CullModeFlagBits::eNone);

        // Lighting uses a single pass label from BeginLighting().
        if (subpass != DefLightingPass)
        {
            mDevice->BeginDebugLabel(commandBuffer, GetSubpassRegion(subpass));
            mLabelActive = true;
        }
        else
        {
            mLabelActive = false;
        }
        mCurrentSubpass = subpass;

        if (subpass == DefLightingPass)
        {
            commandBuffer.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, mFullscreenPipelineLayout, 0,
                1, &mLightingSets[frameIndex], 0, nullptr);
        }
        else
        {
            BindGeometryDescriptors(commandPool, frameIndex);
        }
    }

    void DeferredCompressedPass::BindGeometryDescriptors(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t          frameIndex) const
    {
        if (mGeometryDescriptorsBound)
            return;

        auto commandBuffer = commandPool->GetCommandBuffer();
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mVertexPipelineLayout, 0, 1,
            &mDescriptorSets[frameIndex], 0, nullptr);
        if (mBoneResources)
        {
            auto boneSet = mBoneResources->GetSet(frameIndex);
            commandBuffer.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, mVertexPipelineLayout, 2, 1,
                &boneSet, 0, nullptr);
        }
        mGeometryDescriptorsBound = true;
    }

    void DeferredCompressedPass::DrawImpostors(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t frameIndex, const ImpostorDraw& draw)
    {
        if (!draw.set || !mImpostorPipeline)
            return;

        auto commandBuffer = commandPool->GetCommandBuffer();
        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eGraphics, mImpostorPipeline);
        const std::array sets = {
            mDescriptorSets[frameIndex],
            mMaterialResources->GetBindlessSet(),
            draw.set,
        };
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mImpostorLayout, 0, sets, {});
        commandBuffer.drawIndirect(
            draw.command, 0, 1, sizeof(vk::DrawIndirectCommand));
        // Set 2 replaced the bone set.
        mGeometryDescriptorsBound = false;
    }

    void DeferredCompressedPass::BindGBufferTechnique(
        const std::uint32_t          techniqueId,
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t          frameIndex) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        vk::Pipeline pipeline = mPipelines[DefGBufferPass];
        if (techniqueId < mGBufferTechniques.size() &&
            mGBufferTechniques[techniqueId])
            pipeline = mGBufferTechniques[techniqueId];

        if (mLabelActive && mCurrentSubpass != DefGBufferPass)
        {
            mDevice->EndDebugLabel(commandBuffer);
            mDevice->BeginDebugLabel(
                commandBuffer, GetSubpassRegion(DefGBufferPass));
            mLabelActive = true;
        }
        else if (!mLabelActive)
        {
            mDevice->BeginDebugLabel(
                commandBuffer, GetSubpassRegion(DefGBufferPass));
            mLabelActive = true;
        }

        commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
        commandBuffer.setCullMode(vk::CullModeFlagBits::eNone);
        mCurrentSubpass = DefGBufferPass;

        BindGeometryDescriptors(commandPool, frameIndex);
    }

    void DeferredCompressedPass::AdvanceSubpass(
        const std::uint32_t subpass, const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t frameIndex) const
    {
        NextSubpass(commandPool);
        BindPipeline(subpass, commandPool, frameIndex);
    }

    void DeferredCompressedPass::DrawLighting(
        const skr::Arc<CommandPool>& commandPool, const std::uint32_t,
        const std::uint32_t          lightingDebug) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        struct LightingPush
        {
            std::uint32_t debugMode;
            std::uint32_t tileCountX;
            std::uint32_t reverseZ;
            std::uint32_t pad2;
        } push { lightingDebug, mLightCull.tileCountX,
                 HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                     ? 1u
                     : 0u,
                 0u };

        commandBuffer.pushConstants(
            mFullscreenPipelineLayout, vk::ShaderStageFlagBits::eFragment, 0,
            sizeof(LightingPush), &push);
        commandBuffer.draw(3, 1, 0, 0);
    }

    void DeferredCompressedPass::SetVolumetricImage(
        const std::uint32_t frameIndex, const vk::ImageView view,
        const vk::Sampler sampler)
    {
        if (frameIndex >= mLightingSets.size())
            return;

        if (mBoundVolumetricViews.size() < mLightingSets.size())
        {
            mBoundVolumetricViews.resize(mLightingSets.size());
            mBoundVolumetricSamplers.resize(mLightingSets.size());
        }
        if (mBoundVolumetricViews[frameIndex] == view &&
            mBoundVolumetricSamplers[frameIndex] == sampler)
            return;

        const auto info =
            vk::DescriptorImageInfo {}
                .setSampler(sampler)
                .setImageView(view)
                .setImageLayout(vk::ImageLayout::eGeneral);
        const auto write =
            vk::WriteDescriptorSet {}
                .setDstSet(mLightingSets[frameIndex])
                .setDstBinding(28)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setImageInfo(info);
        mDevice->Get().updateDescriptorSets(write, nullptr);
        mBoundVolumetricViews[frameIndex]    = view;
        mBoundVolumetricSamplers[frameIndex] = sampler;
    }

    void DeferredCompressedPass::PrepareLightingSet(
        const skr::Arc<Image>& ssaoImage,
        const skr::Arc<Image>& shadowMaskImage,
        const std::uint32_t    frameIndex) const
    {
        syncEmissiveCopies();

        const auto ssaoView = ssaoImage->GetImageView();
        if (frameIndex < mLightingSets.size() &&
            (frameIndex >= mBoundSsaoViews.size() ||
             mBoundSsaoViews[frameIndex] != ssaoView))
        {
            if (frameIndex >= mBoundSsaoViews.size())
                mBoundSsaoViews.resize(mLightingSets.size());

            const auto ssaoInfo =
                vk::DescriptorImageInfo {}
                    .setSampler(mGbufferSampler)
                    .setImageView(ssaoView)
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);

            const auto ssaoWrite =
                vk::WriteDescriptorSet {}
                    .setDstSet(mLightingSets[frameIndex])
                    .setDstBinding(15)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(ssaoInfo);
            mDevice->Get().updateDescriptorSets(ssaoWrite, nullptr);
            mBoundSsaoViews[frameIndex] = ssaoView;
        }

        if (shadowMaskImage && frameIndex < mLightingSets.size())
        {
            const auto maskView = shadowMaskImage->GetImageView();
            if (frameIndex >= mBoundShadowMaskViews.size() ||
                mBoundShadowMaskViews[frameIndex] != maskView)
            {
                if (frameIndex >= mBoundShadowMaskViews.size())
                    mBoundShadowMaskViews.resize(mLightingSets.size());

                const auto maskInfo =
                    vk::DescriptorImageInfo {}
                        .setSampler(mGbufferSampler)
                        .setImageView(maskView)
                        .setImageLayout(
                            vk::ImageLayout::eShaderReadOnlyOptimal);

                const auto maskWrite =
                    vk::WriteDescriptorSet {}
                        .setDstSet(mLightingSets[frameIndex])
                        .setDstBinding(17)
                        .setDescriptorType(
                            vk::DescriptorType::eCombinedImageSampler)
                        .setImageInfo(maskInfo);
                mDevice->Get().updateDescriptorSets(maskWrite, nullptr);
                mBoundShadowMaskViews[frameIndex] = maskView;
            }
        }
    }

    void DeferredCompressedPass::BeginLighting(
        const skr::Arc<CommandPool>& commandPool,
        const skr::Arc<Image>&       ssaoImage,
        const skr::Arc<Image>& shadowMaskImage, const std::uint32_t frameIndex,
        const float exposure) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        PrepareLightingSet(ssaoImage, shadowMaskImage, frameIndex);

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::DeferredLighting);

        // Light tiles are only read by the lit path and the Shadows view.
        if (!mLightsCulled &&
            DebugViewNeedsShadowData(mWindowOptions->deferredDebugView))
            CullLights(commandPool, frameIndex);

        const auto lightingFbIndex =
            !mLightingFramebuffers.empty()
                ? std::min(frameIndex, static_cast<std::uint32_t>(
                                           mLightingFramebuffers.size() - 1u))
                : 0u;

        recordLightingDebugInputs(commandBuffer, frameIndex);

        commandBuffer.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(mLightingRenderPass)
                .setFramebuffer(mLightingFramebuffers[lightingFbIndex])
                .setRenderArea(
                    vk::Rect2D().setOffset({ 0, 0 }).setExtent(mExtent)),
            vk::SubpassContents::eInline);

        mLightingActive = true;
        BindPipeline(DefLightingPass, commandPool, frameIndex);
        const std::array emissiveScale { exposure, exposure, exposure, 1.0f };
        commandBuffer.setBlendConstants(emissiveScale.data());
    }

    void DeferredCompressedPass::recordLightingDebugInputs(
        const vk::CommandBuffer& commandBuffer,
        const std::uint32_t      frameIndex) const
    {
        const auto debugView = mWindowOptions->deferredDebugView;
        // SsrRaw keeps the emissive term: the SSR trace reads the lit scene.
        if (debugView == DeferredDebugView::None ||
            debugView == DeferredDebugView::SsrRaw)
            return;

        const auto& slot  = Slot(frameIndex);
        auto        scene = slot.sceneColor->GetImage();
        const auto  range =
            vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setLevelCount(1)
                .setLayerCount(1);
        const auto layers = vk::ImageSubresourceLayers()
                                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                                .setLayerCount(1);

        const auto transition =
            [&](vk::Image image, vk::ImageLayout from, vk::ImageLayout to,
                vk::PipelineStageFlags srcStage, vk::AccessFlags srcAccess,
                vk::PipelineStageFlags dstStage, vk::AccessFlags dstAccess) {
                commandBuffer.pipelineBarrier(
                    srcStage, dstStage, {}, {}, {},
                    vk::ImageMemoryBarrier()
                        .setImage(image)
                        .setSubresourceRange(range)
                        .setOldLayout(from)
                        .setNewLayout(to)
                        .setSrcAccessMask(srcAccess)
                        .setDstAccessMask(dstAccess));
            };

        // The G-buffer pass leaves sceneColor (RT3) in ColorAttachmentOptimal.
        auto sceneLayout    = vk::ImageLayout::eColorAttachmentOptimal;
        auto sceneSrcStage  = vk::PipelineStageFlagBits::eColorAttachmentOutput;
        auto sceneSrcAccess = vk::AccessFlagBits::eColorAttachmentWrite;

        if (debugView == DeferredDebugView::Emissive)
        {
            const auto emissive =
                mEmissiveCopies[frameIndex % mEmissiveCopies.size()]
                    ->GetImage();
            transition(scene, sceneLayout, vk::ImageLayout::eTransferSrcOptimal,
                       sceneSrcStage, sceneSrcAccess,
                       vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eTransferRead);
            transition(emissive, vk::ImageLayout::eUndefined,
                       vk::ImageLayout::eTransferDstOptimal,
                       vk::PipelineStageFlagBits::eTopOfPipe, {},
                       vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eTransferWrite);

            commandBuffer.copyImage(
                scene, vk::ImageLayout::eTransferSrcOptimal, emissive,
                vk::ImageLayout::eTransferDstOptimal,
                vk::ImageCopy()
                    .setSrcSubresource(layers)
                    .setDstSubresource(layers)
                    .setExtent(vk::Extent3D(mExtent.width, mExtent.height, 1)));

            transition(emissive, vk::ImageLayout::eTransferDstOptimal,
                       vk::ImageLayout::eShaderReadOnlyOptimal,
                       vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eTransferWrite,
                       vk::PipelineStageFlagBits::eFragmentShader,
                       vk::AccessFlagBits::eShaderRead);

            sceneLayout    = vk::ImageLayout::eTransferSrcOptimal;
            sceneSrcStage  = vk::PipelineStageFlagBits::eTransfer;
            sceneSrcAccess = vk::AccessFlagBits::eTransferRead;
        }

        // Clear RT3 so lighting (additive blend) writes the debug output
        // over black instead of over the emissive term.
        transition(scene, sceneLayout, vk::ImageLayout::eTransferDstOptimal,
                   sceneSrcStage, sceneSrcAccess,
                   vk::PipelineStageFlagBits::eTransfer,
                   vk::AccessFlagBits::eTransferWrite);
        commandBuffer.clearColorImage(
            scene, vk::ImageLayout::eTransferDstOptimal,
            vk::ClearColorValue(std::array<float, 4> { 0.f, 0.f, 0.f, 0.f }),
            range);
        transition(scene, vk::ImageLayout::eTransferDstOptimal,
                   vk::ImageLayout::eColorAttachmentOptimal,
                   vk::PipelineStageFlagBits::eTransfer,
                   vk::AccessFlagBits::eTransferWrite,
                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                   vk::AccessFlagBits::eColorAttachmentRead |
                       vk::AccessFlagBits::eColorAttachmentWrite);
    }

    void DeferredCompressedPass::syncEmissiveCopies() const
    {
        const bool wanted =
            mWindowOptions->deferredDebugView == DeferredDebugView::Emissive &&
            mEmissiveFactory;
        if (wanted == !mEmissiveCopies.empty())
            return;

        // The lighting sets of in-flight frames reference these images.
        mDevice->WaitIdle();

        if (wanted)
        {
            mEmissiveCopies.reserve(mSlotImages.size());
            for (std::size_t i = 0; i < mSlotImages.size(); ++i)
                mEmissiveCopies.push_back(mEmissiveFactory());
        }
        else
        {
            mEmissiveCopies.clear();
        }

        for (std::size_t i = 0; i < mLightingSets.size(); ++i)
        {
            const auto view =
                wanted ? mEmissiveCopies[i % mEmissiveCopies.size()]
                             ->GetImageView()
                       : Slot(static_cast<std::uint32_t>(i))
                             .albedo->GetImageView();
            const auto info =
                vk::DescriptorImageInfo {}
                    .setSampler(mGbufferSampler)
                    .setImageView(view)
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
            mDevice->Get().updateDescriptorSets(
                vk::WriteDescriptorSet {}
                    .setDstSet(mLightingSets[i])
                    .setDstBinding(27)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(info),
                nullptr);
        }
    }

    void DeferredCompressedPass::CullLights(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t          frameIndex) const
    {
        if (!mLightCull.pipeline || frameIndex >= mLightCull.sets.size())
            return;

        mLightsCulled      = true;
        auto commandBuffer = commandPool->GetCommandBuffer();

        // The tile buffer is shared by every flight slot: wait for the
        // previous frame's lighting to finish reading it (WAR).
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eFragmentShader,
            vk::PipelineStageFlagBits::eComputeShader, {}, {}, {}, {});

        struct CullPush
        {
            Mat4          invProjection;
            std::uint32_t extentX;
            std::uint32_t extentY;
            std::uint32_t tileCountX;
            std::uint32_t flags;
        } push {
            mCullInvProjection[frameIndex],
            mExtent.width,
            mExtent.height,
            mLightCull.tileCountX,
            (HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ) ? 1u
                                                                         : 0u) |
                (mCullPerspective[frameIndex] ? 2u : 0u),
        };

        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eCompute, mLightCull.pipeline);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, mLightCull.pipelineLayout, 0, 1,
            &mLightCull.sets[frameIndex], 0, nullptr);
        commandBuffer.pushConstants(
            mLightCull.pipelineLayout, vk::ShaderStageFlagBits::eCompute, 0,
            sizeof(CullPush), &push);
        commandBuffer.dispatch(mLightCull.tileCountX, mLightCull.tileCountY, 1);

        const auto toLighting =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eFragmentShader, {}, toLighting, {}, {});
    }

    void DeferredCompressedPass::EndLighting(
        const skr::Arc<CommandPool>& commandPool) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        if (mLabelActive)
        {
            mDevice->EndDebugLabel(commandBuffer);
            mLabelActive = false;
        }

        commandBuffer.endRenderPass();
        mDevice->EndDebugLabel(commandBuffer);
        mLightingActive = false;
        mLightsCulled   = false;
    }

    void DeferredCompressedPass::End(
        const skr::Arc<CommandPool> commandPool) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();

        if (mLabelActive)
        {
            mDevice->EndDebugLabel(commandBuffer);
            mLabelActive = false;
        }

        commandBuffer.endRenderPass();
        mDevice->EndDebugLabel(commandBuffer);
    }

    void DeferredCompressedPass::UpdateProjection(
        const ProjectionUniformBuffer& buffer,
        const std::uint32_t            frameIndex) const
    {
        auto upload              = buffer;
        upload.invViewProjection = Inverse(buffer.projection * buffer.view);

        if (frameIndex < mCullInvProjection.size())
        {
            mCullInvProjection[frameIndex] = Inverse(buffer.projection);
            // Perspective projections carry -z (or +z) into w.
            mCullPerspective[frameIndex] =
                std::abs(buffer.projection[2][3]) > 1e-6f;
        }

        const auto offset = frameIndex * sizeof(ProjectionUniformBuffer);
        mUniformBuffer->Copy(&upload, sizeof(ProjectionUniformBuffer), offset);
    }

    const GBufferSlotImages& DeferredCompressedPass::Slot(
        const std::uint32_t frameIndex) const
    {
        static const GBufferSlotImages kEmpty {};
        if (mSlotImages.empty())
            return kEmpty;
        return mSlotImages[frameIndex % mSlotImages.size()];
    }

    const char* DeferredCompressedPass::GetSubpassLabel(
        const std::uint32_t subpass)
    {
        return GetSubpassRegion(subpass).name;
    }

    DebugRegion DeferredCompressedPass::GetSubpassRegion(
        const std::uint32_t subpass)
    {
        switch (subpass)
        {
            case DefDepthPrePass:
                return DebugLabel::DepthPrePass;
            case DefGBufferPass:
                return DebugLabel::GBuffer;
            case DefLightingPass:
                return DebugLabel::DeferredLighting;
            default:
                return { "Unknown", DebugLabel::GeometryColor };
        }
    }

} // namespace FREYA_NAMESPACE
