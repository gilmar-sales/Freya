#include "Freya/Core/Frame/FrameStages.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"

#include "Freya/Internal/VulkanCompat.hpp"

#include "Freya/Builders/AutoExposurePassBuilder.hpp"
#include "Freya/Builders/BillboardPassBuilder.hpp"
#include "Freya/Builders/BloomPassBuilder.hpp"
#include "Freya/Builders/CompositePassBuilder.hpp"
#include "Freya/Builders/DebugDrawPassBuilder.hpp"
#include "Freya/Builders/DeferredCompressedPassBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/MotionBlurPassBuilder.hpp"
#include "Freya/Builders/SharpenPassBuilder.hpp"
#include "Freya/Builders/SsaoPassBuilder.hpp"
#include "Freya/Builders/SsrPassBuilder.hpp"
#include "Freya/Builders/TranslucentPassBuilder.hpp"
#include "Freya/Builders/UiPassBuilder.hpp"
#include "Freya/Builders/VelocityDilatePassBuilder.hpp"
#include "Freya/Builders/VolumetricPassBuilder.hpp"
#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Passes/BloomPass.hpp"
#include "Freya/Core/Upscale/UpscalerFactory.hpp"
#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/RenderTarget.hpp"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace FREYA_NAMESPACE
{
    namespace
    {
        void SetFullViewport(const skr::Arc<CommandPool>& commandPool,
                             const vk::Extent2D           extent)
        {
            const auto commandBuffer = commandPool->GetCommandBuffer();
            auto       viewport =
                vk::Viewport()
                    .setX(0)
                    .setY(0)
                    .setWidth(static_cast<float>(extent.width))
                    .setHeight(static_cast<float>(extent.height))
                    .setMinDepth(0.0f)
                    .setMaxDepth(1.0f);
            auto scissor = vk::Rect2D().setOffset({ 0, 0 }).setExtent(extent);
            commandBuffer.setViewport(0, 1, &viewport);
            commandBuffer.setScissor(0, 1, &scissor);
        }
    } // namespace

    void PickFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.pick || !*ctx.pick || !ctx.pickRequested ||
            !*ctx.pickRequested)
            return;

        if (ctx.resizePickPass)
            ctx.resizePickPass(ctx.VkExtent());

        if (ctx.DispatchCull && ctx.projection)
        {
            const auto viewProj =
                ctx.projection->projection * ctx.projection->view;
            ctx.DispatchCull(viewProj, CullMode::Camera, kTechniqueFilterAll);
        }

        (*ctx.pick)->Render(ctx.commandPool, *ctx.projection,
                            ctx.executePickDraws, ctx.frameIndex);
        (*ctx.pick)->CopyPixel(ctx.commandPool, *ctx.pickX, *ctx.pickY);
        *ctx.pickRequested        = false;
        *ctx.pickAwaitingReadback = true;
    }

    void DeferredGeometryFrameStage::Rebuild(StageContext&         stageCtx,
                                             skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.deferred)
            return;
        ctx.deferred->reset();
        *ctx.deferred = sp.GetService<DeferredCompressedPassBuilder>()->Build(
            ctx.swapChain, ctx.VkExtent());
    }

    void DeferredGeometryFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.deferred || !*ctx.deferred)
            return;

        const glm::mat4 viewProj =
            ctx.projection ? ctx.projection->projection * ctx.projection->view
                           : glm::mat4(1.0f);

        std::uint32_t usedMask = 0x1u;
        if (ctx.usedTechniqueMask)
            usedMask = *ctx.usedTechniqueMask;

        // Every opaque instance lands in exactly one technique list, so the
        // per-technique lists together are the full camera-visible set: the
        // depth prepass draws them instead of a separate all-technique cull.
        // All lists are culled in one batch (one barrier pair, overlapping
        // dispatches).
        if (ctx.projection)
        {
            std::array<CullRequest, kMaxMaterialTechniques> requests {};
            std::uint32_t                                   requestCount = 0;
            for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
            {
                if ((usedMask & (1u << t)) == 0)
                    continue;
                requests[requestCount++] =
                    CullRequest { viewProj, CullMode::Camera, t };
            }
            if (ctx.dispatchCullBatch)
            {
                ctx.dispatchCullBatch(std::span(requests.data(), requestCount));
            }
            else if (ctx.DispatchCull)
            {
                for (std::uint32_t i = 0; i < requestCount; ++i)
                    ctx.DispatchCull(viewProj, CullMode::Camera,
                                     requests[i].techniqueFilter);
            }
        }

        (*ctx.deferred)->Begin(ctx.swapChain, ctx.commandPool);
        SetFullViewport(ctx.commandPool, ctx.VkExtent());

        auto currentSubpass = (*ctx.deferred)->GetCurrentSubpass();
        if (currentSubpass == DefDepthPrePass)
        {
            // Materials are bound: depth.frag alpha-tests Mask materials.
            if (ctx.ExecuteDraws)
            {
                for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
                {
                    if ((usedMask & (1u << t)) != 0)
                        ctx.ExecuteDraws(true, t);
                }
            }
            (*ctx.deferred)->NextSubpass(ctx.commandPool);

            bool drew = false;
            for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
            {
                if ((usedMask & (1u << t)) == 0)
                    continue;
                (*ctx.deferred)
                    ->BindGBufferTechnique(t, ctx.commandPool, ctx.frameIndex);
                if (ctx.ExecuteDraws)
                    ctx.ExecuteDraws(true, t);
                drew = true;
            }
            if (!drew)
            {
                (*ctx.deferred)
                    ->BindGBufferTechnique(0, ctx.commandPool, ctx.frameIndex);
            }
        }
        else if (currentSubpass == DefGBufferPass)
        {
            for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
            {
                if ((usedMask & (1u << t)) == 0)
                    continue;
                (*ctx.deferred)
                    ->BindGBufferTechnique(t, ctx.commandPool, ctx.frameIndex);
                if (ctx.ExecuteDraws)
                    ctx.ExecuteDraws(true, t);
            }
        }

        (*ctx.deferred)->End(ctx.commandPool);

        if (ctx.buildHiZ)
            ctx.buildHiZ();
    }

    void SsaoFrameStage::Rebuild(StageContext&         stageCtx,
                                 skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.ssaoPass)
            return;
        ctx.ssaoPass->reset();
        if (HasFlag(ctx.options->renderFlags, RenderFlags::Ssao))
        {
            *ctx.ssaoPass = sp.GetService<SsaoPassBuilder>()->Build(
                ctx.swapChain, ctx.VkExtent());
        }
        else if (ctx.createSsaoFallback && ctx.ssaoFallbackImage)
        {
            *ctx.ssaoFallbackImage = ctx.createSsaoFallback();
        }
    }

    void SsaoFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        // Debug views that do not show SSAO skip the dispatch; lighting
        // keeps the last result bound and never reads it for them.
        if (!DebugViewNeedsSsao(ctx.options->deferredDebugView))
            return;
        if (!ctx.ssaoPass || !*ctx.ssaoPass || !ctx.deferred || !*ctx.deferred)
            return;

        (*ctx.ssaoPass)
            ->Dispatch(ctx.commandPool,
                       (*ctx.deferred)->GetDepthImage(ctx.frameIndex),
                       (*ctx.deferred)->GetNormalImage(ctx.frameIndex),
                       ctx.projection->view,
                       ctx.projection->projection,
                       HasFlag(ctx.options->renderFlags, RenderFlags::ReverseZ),
                       ctx.options->ssaoRadius,
                       ctx.options->ssaoBias,
                       ctx.options->ssaoPower,
                       ctx.options->ssaoIntensity);
    }

    void VirtualShadowFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!HasFlag(ctx.options->renderFlags, RenderFlags::Shadows))
            return;
        // Update and Render stay paired: skip both when no view reads them.
        if (!DebugViewNeedsShadowData(ctx.options->deferredDebugView))
            return;
        if (!ctx.shadow || !*ctx.shadow || !ctx.deferred || !*ctx.deferred ||
            !ctx.indirectDraw || !ctx.projection || !ctx.lights || !*ctx.lights)
            return;
        const auto& vsm = (*ctx.shadow)->GetVirtualShadowMap();
        if (!vsm)
            return;

        const auto& deferred = *ctx.deferred;
        const auto cameraPos = glm::vec3(glm::inverse(ctx.projection->view)[3]);
        (*ctx.shadow)->Update(**ctx.lights, cameraPos);

        // Local lights mark their pages through the light tiles.
        deferred->CullLights(ctx.commandPool, ctx.frameIndex);
        const VirtualShadowMap::LightInputs lightInputs {
            LightServiceGpu::LightDataInfo(**ctx.lights, ctx.frameIndex),
            deferred->GetLightTileBuffer(),
            deferred->GetLightTileCountX(),
        };
        vsm->Render(
            ctx.commandPool, *ctx.indirectDraw,
            deferred->GetDepthImage(ctx.frameIndex),
            deferred->GetNormalImage(ctx.frameIndex), lightInputs,
            ctx.projection->view, ctx.projection->projection, ctx.VkExtent(),
            HasFlag(ctx.options->renderFlags, RenderFlags::ReverseZ),
            ctx.frameIndex);
    }

    namespace
    {
        /**
         * @brief Resolves the lighting pass's inputs that live in the lighting
         * set: the SSAO term and the (legacy) shadow-mask slot.
         *
         * Shared by the lighting stage and the volumetric stage, which must
         * write these bindings before it binds the set itself.
         */
        bool ResolveLightingInputs(RenderFrameContext& ctx,
                                   skr::Arc<Image>&    ssaoImage,
                                   skr::Arc<Image>&    shadowMaskImage)
        {
            const auto debugView = ctx.options->deferredDebugView;

            if (ctx.ssaoPass && *ctx.ssaoPass)
            {
                ssaoImage = debugView == DeferredDebugView::SsaoRaw
                                ? (*ctx.ssaoPass)->GetRawImage()
                                : (*ctx.ssaoPass)->GetOutputImage();
            }
            else if (ctx.ssaoFallbackImage && *ctx.ssaoFallbackImage)
            {
                ssaoImage = *ctx.ssaoFallbackImage;
            }

            if (!ssaoImage)
                return false;

            // Binding 17 (legacy directional mask) is unused by the shader but
            // still declared: bind the white 1x1.
            if ((!ctx.ssaoFallbackImage || !*ctx.ssaoFallbackImage) &&
                ctx.createSsaoFallback && ctx.ssaoFallbackImage)
                *ctx.ssaoFallbackImage = ctx.createSsaoFallback();
            shadowMaskImage =
                ctx.ssaoFallbackImage ? *ctx.ssaoFallbackImage : nullptr;

            return shadowMaskImage != nullptr;
        }
    } // namespace

    void VolumetricFrameStage::Rebuild(StageContext&         stageCtx,
                                       skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.volumetric || !ctx.deferred || !*ctx.deferred)
            return;
        ctx.volumetric->reset();

        // Always built, so RenderFlags::VolumetricFog can be switched at
        // runtime (Renderer::SetVolumetricFog). Off keeps 1 x 1 x 1 volumes.
        *ctx.volumetric = sp.GetService<VolumetricPassBuilder>()->Build(
            (*ctx.deferred)->GetLightingSetLayout());
    }

    void VolumetricFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.volumetric || !*ctx.volumetric || !ctx.deferred ||
            !*ctx.deferred || !ctx.commandPool || !ctx.lights || !*ctx.lights)
            return;

        auto&      pass = *ctx.volumetric;
        const bool enabled =
            HasFlag(ctx.options->renderFlags, RenderFlags::VolumetricFog);

        // The compute binds the lighting set outside the lighting pass, so
        // every write to it happens first: SSAO / mask inputs, then the volume
        // view. Writes after a bind would invalidate the command buffer.
        skr::Arc<Image> ssaoImage;
        skr::Arc<Image> shadowMaskImage;
        if (ResolveLightingInputs(ctx, ssaoImage, shadowMaskImage))
            (*ctx.deferred)
                ->PrepareLightingSet(ssaoImage, shadowMaskImage,
                                     ctx.frameIndex);

        // Resize is a no-op unless the extent or the enabled state changed.
        pass->Resize(ctx.VkExtent(), enabled);
        (*ctx.deferred)
            ->SetVolumetricImage(ctx.frameIndex,
                                 pass->GetOutputView(ctx.frameIndex),
                                 pass->GetSampler());

        const auto       settings = (*ctx.lights)->GetVolumetricFogSettings();
        VolumetricParams params;
        params.enabled         = enabled;
        params.farZ            = settings.maxDistance;
        params.density         = settings.density;
        params.heightFalloff   = settings.heightFalloff;
        params.baseHeight      = settings.baseHeight;
        params.anisotropy      = settings.anisotropy;
        params.sunStrength     = settings.sunStrength;
        params.ambientStrength = settings.ambientStrength;
        params.ambientColor    = settings.ambientColor;

        pass->Execute(ctx.commandPool, ctx.frameIndex,
                      (*ctx.deferred)->GetLightingSet(ctx.frameIndex), params);
    }

    void LightingFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.deferred || !*ctx.deferred)
            return;

        const auto debugView     = ctx.options->deferredDebugView;
        const auto lightingDebug = static_cast<std::uint32_t>(debugView);

        skr::Arc<Image> ssaoImage;
        skr::Arc<Image> shadowMaskImage;
        if (!ResolveLightingInputs(ctx, ssaoImage, shadowMaskImage))
            return;

        (*ctx.deferred)
            ->BeginLighting(ctx.commandPool, ssaoImage, shadowMaskImage,
                            ctx.frameIndex);
        SetFullViewport(ctx.commandPool, ctx.VkExtent());
        (*ctx.deferred)
            ->DrawLighting(ctx.commandPool, ctx.frameIndex, lightingDebug);
        (*ctx.deferred)->EndLighting(ctx.commandPool);
    }

    void SsrFrameStage::Rebuild(StageContext&         stageCtx,
                                skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.ssr || !ctx.deferred || !*ctx.deferred)
            return;
        ctx.ssr->reset();

        // Always built, so RenderFlags::Ssr can be switched at runtime
        // (Renderer::SetSsr). Off costs one trace image per frame slot.
        std::vector<skr::Arc<Image>> sceneImages;
        sceneImages.reserve(ctx.options->frameCount);
        for (std::uint32_t i = 0; i < ctx.options->frameCount; ++i)
            sceneImages.push_back((*ctx.deferred)->GetSceneColorImage(i));

        *ctx.ssr = sp.GetService<SsrPassBuilder>()->Build(
            (*ctx.deferred)->GetLightingSetLayout(), sceneImages,
            ctx.VkExtent());
    }

    void SsrFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.ssr || !*ctx.ssr || !ctx.deferred || !*ctx.deferred ||
            !ctx.commandPool)
            return;
        const bool rawView =
            ctx.options->deferredDebugView == DeferredDebugView::SsrRaw;
        if (!rawView && !HasFlag(ctx.options->renderFlags, RenderFlags::Ssr))
            return;

        // The trace reads the same lighting set as the lighting pass, so its
        // SSAO and mask inputs are bound before the trace records.
        skr::Arc<Image> ssaoImage;
        skr::Arc<Image> shadowMaskImage;
        if (ResolveLightingInputs(ctx, ssaoImage, shadowMaskImage))
            (*ctx.deferred)
                ->PrepareLightingSet(ssaoImage, shadowMaskImage,
                                     ctx.frameIndex);

        const auto&      settings = ctx.options->ssr;
        SsrPushConstants params;
        params.maxRoughness = std::clamp(settings.maxRoughness, 0.0f, 1.0f);
        params.maxDistance  = std::max(settings.maxDistance, 0.01f);
        params.thickness    = std::max(settings.thickness, 0.0f);
        params.intensity    = std::max(settings.intensity, 0.0f);
        params.maxSteps     = std::max(settings.maxSteps, 1u);
        params.reverseZ =
            HasFlag(ctx.options->renderFlags, RenderFlags::ReverseZ) ? 1u : 0u;

        (*ctx.ssr)->Execute(ctx.commandPool, ctx.frameIndex,
                            (*ctx.deferred)->GetLightingSet(ctx.frameIndex),
                            params, rawView);
    }

    void MotionBlurFrameStage::Rebuild(StageContext&         stageCtx,
                                       skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.motionBlur)
            return;
        ctx.motionBlur->reset();
        if (!HasFlag(ctx.options->renderFlags, RenderFlags::MotionBlur))
            return;
        *ctx.motionBlur = sp.GetService<MotionBlurPassBuilder>()->Build(
            ctx.VkExtent(), ctx.options->frameCount);
    }

    void MotionBlurFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!HasFlag(ctx.options->renderFlags, RenderFlags::MotionBlur))
            return;
        // Debug output is not a rendered frame: do not blur it.
        if (IsDeferredDebugActive(ctx.options->deferredDebugView))
            return;
        if (!ctx.motionBlur || !*ctx.motionBlur || !ctx.deferred ||
            !*ctx.deferred)
            return;

        const MotionBlurParams params {
            .shutter   = ctx.options->motionBlurShutter,
            .maxPixels = ctx.options->motionBlurMaxPixels,
            .jitterX   = ctx.velocityJitterDelta.x,
            .jitterY   = ctx.velocityJitterDelta.y,
        };
        (*ctx.motionBlur)
            ->Apply(ctx.commandPool, ctx.frameIndex,
                    (*ctx.deferred)->GetSceneColorImage(ctx.frameIndex),
                    (*ctx.deferred)->GetVelocityImage(ctx.frameIndex), params);
    }

    void TranslucentFrameStage::Rebuild(StageContext&         stageCtx,
                                        skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.translucent || !ctx.deferred || !*ctx.deferred)
            return;
        ctx.translucent->reset();
        *ctx.translucent = sp.GetService<TranslucentPassBuilder>()->Build(
            ctx.swapChain, (*ctx.deferred)->GetDepthImage(ctx.frameIndex),
            ctx.VkExtent());
    }

    void TranslucentFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.translucent || !*ctx.translucent || !ctx.deferred ||
            !*ctx.deferred || !ctx.projection)
            return;

        (*ctx.translucent)->UpdateProjection(*ctx.projection, ctx.frameIndex);

        if (ctx.DispatchCull)
        {
            const auto viewProj =
                ctx.projection->projection * ctx.projection->view;
            ctx.DispatchCull(viewProj, CullMode::Translucent,
                             kTechniqueFilterAll);
        }

        auto layout = (*ctx.translucent)->GetAccumulatePipelineLayout();
        if (ctx.drawPipelineLayoutOverride)
            *ctx.drawPipelineLayoutOverride = layout;

        const auto opaque = (*ctx.deferred)->GetSceneColorImage(ctx.frameIndex);

        (*ctx.translucent)
            ->BeginAccumulate(ctx.commandPool, opaque, ctx.frameIndex);
        SetFullViewport(ctx.commandPool, ctx.VkExtent());
        if (ctx.ExecuteDraws)
            ctx.ExecuteDraws(true, kTechniqueFilterAll);
        (*ctx.translucent)->EndAccumulate(ctx.commandPool);

        if (ctx.drawPipelineLayoutOverride)
            *ctx.drawPipelineLayoutOverride = vk::PipelineLayout {};

        (*ctx.translucent)->Resolve(ctx.commandPool, opaque, ctx.frameIndex);
    }

    void BillboardVfxFrameStage::Rebuild(StageContext&         stageCtx,
                                         skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.billboardPass || !ctx.deferred || !*ctx.deferred)
            return;
        ctx.billboardPass->reset();
        const auto depth   = (*ctx.deferred)->GetDepthImage(ctx.frameIndex);
        *ctx.billboardPass = sp.GetService<BillboardPassBuilder>()->Build(
            ctx.swapChain, depth, ctx.VkExtent());

        // The HDR pass writes the reactive mask (translucent coverage) next
        // to the scene color, so both come from the translucent pass. It is
        // always built with the renderer; without it no HDR target is bound.
        std::vector<skr::Arc<Image>> colors;
        std::vector<skr::Arc<Image>> masks;
        if (ctx.translucent && *ctx.translucent)
        {
            colors.reserve(ctx.options->frameCount);
            masks.reserve(ctx.options->frameCount);
            for (std::uint32_t i = 0; i < ctx.options->frameCount; ++i)
            {
                colors.push_back(
                    (*ctx.translucent)->GetSceneWithTranslucency(i));
                masks.push_back((*ctx.translucent)->GetReactiveMask(i));
            }
        }
        if (*ctx.billboardPass)
            (*ctx.billboardPass)
                ->UpdateHdrTargets(colors, masks, depth, ctx.VkExtent());
    }

    void BillboardVfxFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.billboardPass || !*ctx.billboardPass || !ctx.billboardDraw ||
            !ctx.projection)
            return;
        const auto& proj = *ctx.projection;
        (*ctx.billboardPass)
            ->Draw(ctx.commandPool, ctx.swapChain, BillboardTarget::Hdr,
                   BillboardLayer::Vfx, *ctx.billboardDraw, proj.view,
                   proj.projection);
        // Scaled frames have no output-sized LDR pass (BillboardUi), so the
        // UI billboards are drawn here, into the scene before the upscale.
        if (ctx.IsScaled())
            (*ctx.billboardPass)
                ->Draw(ctx.commandPool, ctx.swapChain, BillboardTarget::Hdr,
                       BillboardLayer::Ui, *ctx.billboardDraw, proj.view,
                       proj.projection);
    }

    void BillboardUiFrameStage::Rebuild(StageContext&         stageCtx,
                                        skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.billboardPass || !*ctx.billboardPass || !ctx.deferred ||
            !*ctx.deferred)
            return;
        (void) sp;
        if (ctx.IsScaled())
        {
            // No LDR framebuffers: the UI billboards are drawn into the scene
            // by BillboardVfxFrameStage. Drop any built for the old size.
            (*ctx.billboardPass)->UpdateLdrDepth({}, ctx.swapChain);
            return;
        }
        if (ctx.outputTarget && *ctx.outputTarget)
        {
            (*ctx.billboardPass)
                ->UpdateLdrOffscreen(
                    (*ctx.outputTarget)->GetColorImage(),
                    (*ctx.deferred)->GetDepthImage(ctx.frameIndex),
                    ctx.VkExtent());
        }
        else
        {
            (*ctx.billboardPass)
                ->UpdateLdrDepth((*ctx.deferred)->GetDepthImage(ctx.frameIndex),
                                 ctx.swapChain);
        }
    }

    void BillboardUiFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.billboardPass || !*ctx.billboardPass || !ctx.billboardDraw ||
            !ctx.projection)
            return;
        // Post-composite LDR: swapchain or offscreen viewport (no bloom).
        // Scaled frames draw these in BillboardVfxFrameStage instead.
        if (ctx.IsScaled())
            return;
        const auto& proj = *ctx.projection;
        (*ctx.billboardPass)
            ->Draw(ctx.commandPool, ctx.swapChain, BillboardTarget::Ldr,
                   BillboardLayer::Ui, *ctx.billboardDraw, proj.view,
                   proj.projection);
    }

    void UpscaleFrameStage::Rebuild(StageContext&         stageCtx,
                                    skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (ctx.sharpen)
            ctx.sharpen->reset();
        if (ctx.velocityDilate)
            ctx.velocityDilate->reset();
        if (!ctx.upscaler)
            return;
        ctx.upscaler->reset();
        if (ctx.options->upscaler == UpscalerKind::None || !ctx.commandPool)
            return;

        const auto device = ctx.commandPool->GetDevice();
        *ctx.upscaler     = CreateUpscaler(
            ctx.options->upscaler, device, sp,
            HasFlag(ctx.options->renderFlags, RenderFlags::ReverseZ),
            ctx.options->frameCount, ctx.options->upscalerQuality);
        if (!*ctx.upscaler)
            return;
        (*ctx.upscaler)->Resize(ctx.renderExtent, ctx.outputExtent);

        // Foremost-surface velocity: sized to the render extent, it feeds
        // only the upscaler (the motion blur keeps the raw velocity).
        if (ctx.velocityDilate)
            *ctx.velocityDilate =
                VelocityDilatePassBuilder(
                    device, sp.GetService<EngineOptions>()->shaderRoot, sp)
                    .Build(ctx.renderExtent, ctx.options->frameCount);

        // The sharpen pass reads the upscaler outputs, so it is built after
        // Resize. It runs for every backend, keeping FSR and XeSS identical.
        if (!ctx.sharpen)
            return;
        std::vector<skr::Arc<Image>> upscaled;
        upscaled.reserve(ctx.options->frameCount);
        for (std::uint32_t frame = 0; frame < ctx.options->frameCount; ++frame)
            upscaled.push_back((*ctx.upscaler)->GetOutputImage(frame));
        *ctx.sharpen =
            SharpenPassBuilder(device, sp.GetService<EngineOptions>()->shaderRoot,
                               sp)
                .Build(upscaled, ctx.outputExtent, ctx.options->frameCount);
    }

    void UpscaleFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.upscaler || !*ctx.upscaler || !ctx.commandPool)
            return;
        // Debug output is not a rendered frame: do not upscale it.
        if (IsDeferredDebugActive(ctx.options->deferredDebugView))
            return;
        if (!ctx.deferred || !*ctx.deferred)
            return;

        const auto&     deferred = *ctx.deferred;
        skr::Arc<Image> sceneColor;
        if (ctx.translucent && *ctx.translucent)
            sceneColor =
                (*ctx.translucent)->GetSceneWithTranslucency(ctx.frameIndex);
        if (!sceneColor)
            sceneColor = deferred->GetSceneColorImage(ctx.frameIndex);
        if (!sceneColor)
            return;

        UpscaleFrameInputs inputs;
        inputs.sceneColor = sceneColor;
        inputs.depth      = deferred->GetDepthImage(ctx.frameIndex);
        inputs.velocity   = deferred->GetVelocityImage(ctx.frameIndex);
        if (ctx.translucent && *ctx.translucent)
        {
            inputs.reactiveMask =
                (*ctx.translucent)->GetReactiveMask(ctx.frameIndex);
            inputs.transparencyComposition =
                (*ctx.translucent)->GetTransparencyComposition(ctx.frameIndex);
        }
        inputs.renderExtent = ctx.renderExtent;
        inputs.outputExtent = ctx.outputExtent;
        if (ctx.jitterPixels)
            inputs.jitterPixels = *ctx.jitterPixels;
        inputs.frameTimeDeltaMs = ctx.frameTimeDeltaMs;
        inputs.resetHistory     = ctx.resetUpscalerHistory;
        inputs.cameraNear       = ctx.cameraNear;
        inputs.cameraFar        = ctx.options->drawDistance;
        // Vertical FOV from the projection's y scale: P[1][1] = 1 / tan(fov/2).
        if (ctx.projection)
            inputs.cameraFovYRadians =
                2.0f * std::atan(1.0f / ctx.projection->projection[1][1]);
        inputs.frameIndex = ctx.frameIndex;
        if (!inputs.sceneColor || !inputs.depth || !inputs.velocity)
            return;
        const auto commandBuffer = ctx.commandPool->GetCommandBuffer();
        if (inputs.reactiveMask)
        {
            // The mask is a color attachment of the translucent resolve and
            // the billboard HDR pass; the upscaler reads it in compute.
            vk::ImageMemoryBarrier toRead {};
            toRead.setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(inputs.reactiveMask->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                vk::PipelineStageFlagBits::eComputeShader, {}, {}, {}, toRead);
        }
        // The dilation also blends the translucent layer's own velocity by
        // its coverage, so it needs the translucent pass.
        if (ctx.velocityDilate && *ctx.velocityDilate && ctx.translucent &&
            *ctx.translucent && inputs.transparencyComposition)
        {
            const bool reverseZ =
                HasFlag(ctx.options->renderFlags, RenderFlags::ReverseZ);
            const auto translucentVelocity =
                (*ctx.translucent)->GetTranslucentVelocity(inputs.frameIndex);
            if (translucentVelocity)
            {
                (*ctx.velocityDilate)
                    ->Execute(commandBuffer, inputs.frameIndex, inputs.depth,
                              inputs.velocity, translucentVelocity,
                              inputs.transparencyComposition, reverseZ);
                inputs.velocity =
                    (*ctx.velocityDilate)->GetOutputImage(inputs.frameIndex);
            }
        }
        (*ctx.upscaler)->Execute(commandBuffer, inputs);
        if (ctx.sharpen && *ctx.sharpen)
            (*ctx.sharpen)
                ->Execute(commandBuffer, inputs.frameIndex,
                          ctx.options->sharpness);
    }

    namespace
    {
        // Defined with the other composite helpers further down.
        skr::Arc<Image> UpscaledScene(const RenderFrameContext& ctx,
                                      std::uint32_t             frame);
    } // namespace

    void AutoExposureFrameStage::Rebuild(StageContext&         stageCtx,
                                         skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.autoExposure)
            return;
        ctx.autoExposure->reset();

        // Always built, so RenderFlags::AutoExposure can be switched at
        // runtime (Renderer::SetAutoExposure). Off costs two buffer fills per
        // frame and leaves the multiplier at 1.0.
        *ctx.autoExposure = sp.GetService<AutoExposurePassBuilder>()->Build();
    }

    void AutoExposureFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.autoExposure || !*ctx.autoExposure || !ctx.commandPool)
            return;
        if (!HasFlag(ctx.options->renderFlags, RenderFlags::AutoExposure))
        {
            (*ctx.autoExposure)->ResetOutput(ctx.commandPool, ctx.frameIndex);
            return;
        }
        // Debug views are not tonemapped, so the multiplier would not show.
        if (IsDeferredDebugActive(ctx.options->deferredDebugView))
            return;

        // Same scene the composite reads: upscaled when an upscaler runs,
        // otherwise the (output-sized) lit scene.
        skr::Arc<Image> scene = UpscaledScene(ctx, ctx.frameIndex);
        if (!scene && ctx.translucent && *ctx.translucent)
            scene =
                (*ctx.translucent)->GetSceneWithTranslucency(ctx.frameIndex);
        else if (!scene && ctx.deferred && *ctx.deferred)
            scene = (*ctx.deferred)->GetSceneColorImage(ctx.frameIndex);
        if (!scene || !ctx.compositeSampler || !*ctx.compositeSampler)
            return;

        AutoExposureParams params;
        params.minLog2Lum = ctx.options->autoExposureMinEv;
        params.maxLog2Lum = ctx.options->autoExposureMaxEv;
        params.minEv      = ctx.options->autoExposureMinEv;
        params.maxEv      = ctx.options->autoExposureMaxEv;
        params.speedUp    = ctx.options->autoExposureSpeedUp;
        params.speedDown  = ctx.options->autoExposureSpeedDown;
        params.compensationEv =
            ctx.lights && *ctx.lights
                ? (*ctx.lights)->GetAutoExposureCompensation()
                : ctx.options->autoExposureCompensationEv;

        (*ctx.autoExposure)
            ->Execute(ctx.commandPool, ctx.frameIndex, scene,
                      *ctx.compositeSampler, ToVkExtent(ctx.outputExtent),
                      params, ctx.frameTimeDeltaMs * 0.001f);
    }

    void BloomFrameStage::Rebuild(StageContext&         stageCtx,
                                  skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.bloom)
            return;
        ctx.bloom->reset();
        if (!HasFlag(ctx.options->renderFlags, RenderFlags::Bloom))
            return;

        skr::Arc<Image> bloomSource;
        if (ctx.translucent && *ctx.translucent)
            bloomSource = (*ctx.translucent)->GetSceneWithTranslucency(0);
        else if (ctx.deferred && *ctx.deferred)
            bloomSource = (*ctx.deferred)->GetSceneColorImage(0);
        if (!bloomSource)
            return;

        *ctx.bloom = sp.GetService<BloomPassBuilder>()->Build(
            ctx.swapChain, bloomSource, ctx.VkExtent());

        if (ctx.translucent && *ctx.translucent)
        {
            for (std::uint32_t frame = 0; frame < ctx.options->frameCount;
                 ++frame)
            {
                if (auto src =
                        (*ctx.translucent)->GetSceneWithTranslucency(frame))
                    (*ctx.bloom)->SetThresholdInput(frame, src);
            }
        }
    }

    namespace
    {
        // Debug views skip bloom, but the composite still samples this frame's
        // bloom-up target (with strength zero). The target was never written,
        // so it holds garbage that may be NaN: clear it to black and leave it
        // readable.
        void ClearBloomUpForDebug(RenderFrameContext& ctx)
        {
            auto target = (*ctx.bloom)->GetBloomUpImage(ctx.frameIndex);
            if (!target)
                return;

            const auto commandBuffer = ctx.commandPool->GetCommandBuffer();
            const auto image         = target->GetImage();
            const auto range =
                vk::ImageSubresourceRange()
                    .setAspectMask(vk::ImageAspectFlagBits::eColor)
                    .setBaseMipLevel(0)
                    .setLevelCount(vk::RemainingMipLevels)
                    .setBaseArrayLayer(0)
                    .setLayerCount(1);

            const auto barrier =
                [&](vk::ImageLayout from, vk::ImageLayout to,
                    vk::PipelineStageFlags srcStage, vk::AccessFlags srcAccess,
                    vk::PipelineStageFlags dstStage,
                    vk::AccessFlags        dstAccess) {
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

            barrier(vk::ImageLayout::eUndefined,
                    vk::ImageLayout::eTransferDstOptimal,
                    vk::PipelineStageFlagBits::eTopOfPipe, {},
                    vk::PipelineStageFlagBits::eTransfer,
                    vk::AccessFlagBits::eTransferWrite);
            commandBuffer.clearColorImage(
                image, vk::ImageLayout::eTransferDstOptimal,
                vk::ClearColorValue(
                    std::array<float, 4> { 0.f, 0.f, 0.f, 0.f }),
                range);
            barrier(vk::ImageLayout::eTransferDstOptimal,
                    vk::ImageLayout::eShaderReadOnlyOptimal,
                    vk::PipelineStageFlagBits::eTransfer,
                    vk::AccessFlagBits::eTransferWrite,
                    vk::PipelineStageFlagBits::eFragmentShader,
                    vk::AccessFlagBits::eShaderRead);
        }
    } // namespace

    void BloomFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        // Bloom off: the composite samples a 1x1 black texture, so there is
        // no full-res target to clear here.
        if (!ctx.bloom || !*ctx.bloom)
            return;
        if (IsDeferredDebugActive(ctx.options->deferredDebugView))
        {
            if (ctx.commandPool)
                ClearBloomUpForDebug(ctx);
            return;
        }

        if ((!ctx.translucent || !*ctx.translucent) && ctx.deferred &&
            *ctx.deferred)
        {
            (*ctx.bloom)
                ->SetThresholdInput(
                    ctx.frameIndex,
                    (*ctx.deferred)->GetSceneColorImage(ctx.frameIndex));
        }

        const auto commandBuffer = ctx.commandPool->GetCommandBuffer();
        const auto bloomExtent =
            ScaledExtent(ctx.VkExtent(), ctx.options->bloomResolutionDivisor);
        const auto halfW = bloomExtent.width;
        const auto halfH = bloomExtent.height;

        auto bloomViewport =
            vk::Viewport()
                .setX(0)
                .setY(0)
                .setWidth(static_cast<float>(halfW))
                .setHeight(static_cast<float>(halfH))
                .setMinDepth(0.0f)
                .setMaxDepth(1.0f);

        auto bloomScissor = vk::Rect2D().setOffset({ 0, 0 }).setExtent(
            vk::Extent2D { halfW, halfH });

        commandBuffer.setViewport(0, 1, &bloomViewport);
        commandBuffer.setScissor(0, 1, &bloomScissor);

        (*ctx.bloom)->Begin(ctx.commandPool, ctx.frameIndex);
        (*ctx.bloom)->DrawFullscreenTriangle(ctx.commandPool);
        (*ctx.bloom)
            ->AdvanceSubpass(BloomDownsampleSubpass, ctx.commandPool,
                             ctx.frameIndex);
        (*ctx.bloom)->DrawFullscreenTriangle(ctx.commandPool);
        (*ctx.bloom)
            ->AdvanceSubpass(BloomUpsampleSubpass, ctx.commandPool,
                             ctx.frameIndex);
        (*ctx.bloom)->DrawFullscreenTriangle(ctx.commandPool);
        (*ctx.bloom)->End(ctx.commandPool);
        // The composite samples the half-res up image directly with a
        // bilinear sampler — equivalent to the former linear blit to a
        // full-res copy, without the extra full-res write + read.
    }

    namespace
    {
        /// Output-sized scene from the upscaler, when it ran for this frame.
        /// Null when no upscaler is active or the debug view bypasses it; the
        /// caller then composites the render-resolution scene.
        skr::Arc<Image> UpscaledScene(const RenderFrameContext& ctx,
                                      const std::uint32_t       frame)
        {
            if (!ctx.upscaler || !*ctx.upscaler)
                return {};
            if (IsDeferredDebugActive(ctx.options->deferredDebugView))
                return {};
            if (ctx.sharpen && *ctx.sharpen)
                return (*ctx.sharpen)->GetOutputImage(frame);
            return (*ctx.upscaler)->GetOutputImage(frame);
        }
    } // namespace

    void CompositeFrameStage::Rebuild(StageContext&         stageCtx,
                                      skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.composite)
            return;
        ctx.composite->reset();
        *ctx.composite =
            sp.GetService<CompositePassBuilder>()->Build(ctx.swapChain);

        // The builder bound a 1.0 factor; point at the auto exposure result
        // when that stage exists (it is rebuilt before the composite).
        if (ctx.autoExposure && *ctx.autoExposure)
        {
            for (std::uint32_t frame = 0; frame < ctx.options->frameCount;
                 frame++)
                (*ctx.composite)
                    ->SetExposureBuffer(
                        frame, (*ctx.autoExposure)->GetExposureBuffer(frame));
        }

        if (!ctx.compositeSampler || !*ctx.compositeSampler)
            return;

        for (std::uint32_t frame = 0; frame < ctx.options->frameCount; frame++)
        {
            skr::Arc<Image> bloom;
            if (ctx.bloom && *ctx.bloom)
                bloom = (*ctx.bloom)->GetBloomUpImage(frame);
            if (!bloom && ctx.bloomFallbackImage)
                bloom = *ctx.bloomFallbackImage;

            skr::Arc<Image> scene = UpscaledScene(ctx, frame);
            if (!scene && ctx.translucent && *ctx.translucent)
                scene = (*ctx.translucent)->GetSceneWithTranslucency(frame);
            else if (!scene && ctx.deferred && *ctx.deferred)
                scene = (*ctx.deferred)->GetSceneColorImage(frame);
            if (!scene || !bloom)
                continue;
            (*ctx.composite)
                ->UpdateDescriptorSet(frame, scene, bloom,
                                      *ctx.compositeSampler);
        }
    }

    void CompositeFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.beginComposite)
            return;

        // The composite writes the final image, which is output-sized.
        SetFullViewport(ctx.commandPool, ToVkExtent(ctx.outputExtent));

        skr::Arc<Image> scene = UpscaledScene(ctx, ctx.frameIndex);
        if (!scene && ctx.translucent && *ctx.translucent)
            scene =
                (*ctx.translucent)->GetSceneWithTranslucency(ctx.frameIndex);
        else if (!scene && ctx.deferred && *ctx.deferred)
            scene = (*ctx.deferred)->GetSceneColorImage(ctx.frameIndex);
        if (!scene)
            return;

        ctx.beginComposite(
            ctx.frameIndex, scene,
            !IsDeferredDebugActive(ctx.options->deferredDebugView));
        if (ctx.commitPrevViewProjection)
            ctx.commitPrevViewProjection();
    }

    void DebugDrawFrameStage::Rebuild(StageContext&         stageCtx,
                                      skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.debugDrawPass)
            return;
        ctx.debugDrawPass->reset();
        *ctx.debugDrawPass =
            sp.GetService<DebugDrawPassBuilder>()->Build(ctx.swapChain);
        if (!*ctx.debugDrawPass)
            return;
        if (ctx.outputTarget && *ctx.outputTarget)
        {
            (*ctx.debugDrawPass)
                ->UpdateOffscreen((*ctx.outputTarget)->GetColorImage(),
                                  ToVkExtent(ctx.outputExtent));
        }
    }

    void DebugDrawFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (ctx.drawDebugOverlay)
            ctx.drawDebugOverlay();
    }

    void ScreenUiFrameStage::Rebuild(StageContext&         stageCtx,
                                     skr::ServiceProvider& sp)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.uiPass)
            return;
        ctx.uiPass->reset();
        *ctx.uiPass = sp.GetService<UiPassBuilder>()->Build(ctx.swapChain);
        if (!*ctx.uiPass)
            return;
        if (ctx.outputTarget && *ctx.outputTarget)
        {
            (*ctx.uiPass)
                ->UpdateOffscreen((*ctx.outputTarget)->GetColorImage(),
                                  ToVkExtent(ctx.outputExtent));
        }
    }

    void ScreenUiFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.uiPass || !*ctx.uiPass || !ctx.uiDraw || ctx.uiDraw->Empty())
            return;
        const float scale = ctx.uiLogicalScale && *ctx.uiLogicalScale > 0.f
                                ? *ctx.uiLogicalScale
                                : 1.f;
        (*ctx.uiPass)
            ->Draw(ctx.commandPool, ctx.swapChain, *ctx.uiDraw,
                   ToVkExtent(ctx.outputExtent), scale);
    }

    void ModelPreviewFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (ctx.recordModelPreviews)
            ctx.recordModelPreviews();
    }

    void GpuAnimFrameStage::Execute(StageContext& stageCtx)
    {
        auto& ctx = AsRenderFrameContext(stageCtx);
        if (!ctx.gpuAnim || !*ctx.gpuAnim)
            return;
        (*ctx.gpuAnim)->Dispatch(ctx.commandPool, ctx.frameIndex);
    }

} // namespace FREYA_NAMESPACE
