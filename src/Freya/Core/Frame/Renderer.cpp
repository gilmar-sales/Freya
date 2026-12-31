#include <numbers>

#include "Freya/Compute/ComputeHost.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"
#include "Freya/Internal/RendererImpl.hpp"

#include "Freya/Internal/VulkanCompat.hpp"

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/SceneTransform.hpp"
#include "Freya/Builders/BloomPassBuilder.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/CloudPassBuilder.hpp"
#include "Freya/Builders/CompositePassBuilder.hpp"
#include "Freya/Builders/DeferredCompressedPassBuilder.hpp"
#include "Freya/Builders/GpuAnimPassBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/RenderTargetBuilder.hpp"
#include "Freya/Builders/SwapChainBuilder.hpp"
#include "Freya/Core/Frame/FrameStages.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Core/Passes/PickPass.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Upscale/Jitter.hpp"
#include "Freya/Core/Upscale/UpscalerFactory.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"

#include "Freya/Math/Math.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace FREYA_NAMESPACE
{
    namespace
    {
    } // namespace

    Renderer::Impl::Impl(
        const skr::Arc<Instance>& instance, const skr::Arc<Surface>& surface,
        const skr::Arc<PhysicalDevice>& physicalDevice,
        const skr::Arc<Device>& device, const skr::Arc<SwapChain>& swapChain,
        const skr::Arc<DeferredCompressedPass>& deferredPass,
        const skr::Arc<BloomPass>&              bloomPass,
        const skr::Arc<SsaoPass>&               ssaoPass,
        const skr::Arc<CompositePass>&          compositePass,
        const skr::Arc<DebugDrawPass>&          debugDrawPass,
        const skr::Arc<GpuAnimPass>&            gpuAnimPass,
        const skr::Arc<CommandPool>&            commandPool,
        const skr::Arc<LightService>&           lightService,
        const skr::Arc<ShadowPass>&             shadowPass,
        const skr::Arc<PickPass>&               pickPass,
        const skr::Arc<skr::ServiceProvider>&   serviceProvider,
        const skr::Arc<WindowOptions>&          freyaOptions,
        const skr::Arc<EventManager>&           eventManager) :
        mInstance(instance), mSurface(surface), mPhysicalDevice(physicalDevice),
        mDevice(device), mSwapChain(swapChain), mDeferredPass(deferredPass),
        mBloomPass(bloomPass), mSsaoPass(ssaoPass),
        mCompositePass(compositePass), mDebugDrawPass(debugDrawPass),
        mGpuAnimPass(gpuAnimPass), mGpuAnimSystem(this),
        mCommandPool(commandPool), mLightService(lightService),
        mShadowPass(shadowPass), mPickPass(pickPass),
        mServiceProvider(serviceProvider), mWindowOptions(freyaOptions),
        mEventManager(eventManager), mCurrentProjection({}),
        mMeshPool(serviceProvider->GetService<MeshPool>()),
        mIndirectDraw(serviceProvider->GetService<IndirectDrawSystem>())
    {
        if (!HasFlag(freyaOptions->renderFlags, RenderFlags::Ssao))
            mSsaoQuality = SsaoQuality::Off;
        mBloomQuality = HasFlag(freyaOptions->renderFlags, RenderFlags::Bloom)
                            ? freyaOptions->bloomQuality
                            : BloomQuality::Off;

        if (mLightService)
            mLightService->SetRenderFlags(
                LightServiceRenderFlags(*freyaOptions));
        if (mLightService && freyaOptions->lightUnits == LightUnits::Physical &&
            freyaOptions->environmentIlluminance)
        {
            const auto ibl = serviceProvider->GetService<IBLService>();
            if (!ibl->IsProceduralSky() && ibl->GetIlluminance() > 0.0f)
                LightServiceGpu::SetPhysicalIblScale(
                    *mLightService, *freyaOptions->environmentIlluminance /
                                        ibl->GetIlluminance());
        }

        ClearProjections();

        mEventManager->Subscribe<WindowResizeEvent>(
            [this](WindowResizeEvent event) {
                if (!event.handled)
                {
                    mResizeEvent = event;
                }
            });
        mUiContext.BindEvents(*mEventManager);

        // Composite samples the first bloom level directly with this
        // bilinear sampler (same filter the old full-res blit used); when
        // bloom is off it samples a 1x1 black texture instead of a cleared
        // full-res target.
        mBloomFallbackImage = createSolidImage({ 0, 0, 0, 0 });

        mCompositeSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eLinear)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

        mCompositeDepthSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eNearest)
                .setMinFilter(vk::Filter::eNearest)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

        if (!HasFlag(mWindowOptions->renderFlags, RenderFlags::Ssao))
            mSsaoFallbackImage = createSsaoFallbackImage();

        registerDefaultFrameStages();
        createFrameTimestampPool();
        rebuildSceneResources();
    }

    void Renderer::Impl::createFrameTimestampPool()
    {
        destroyFrameTimestampPool();
        if (!mDevice || !mWindowOptions)
            return;

        auto physical = mDevice->GetPhysicalDevice();
        if (!physical)
            return;

        const auto props = physical->Get().getProperties();
        if (props.limits.timestampPeriod <= 0.f)
            return;

        const auto family = mDevice->GetQueueFamilyIndices().graphicsFamily;
        if (!family)
            return;
        const auto qProps = physical->Get().getQueueFamilyProperties();
        if (*family >= qProps.size() || qProps[*family].timestampValidBits == 0)
            return;

        // Indexed by flight slot (GetCurrentFrameIndex), so size by the
        // flight-slot count, not the swapchain image count.
        const std::uint32_t frameCount =
            std::max<std::uint32_t>(1u, mWindowOptions->frameCount);
        const auto queriesPerFrame = kMaxFrameGpuStages * kTimestampsPerStage;
        try
        {
            mFrameTimestampPool = mDevice->Get().createQueryPool(
                vk::QueryPoolCreateInfo()
                    .setQueryType(vk::QueryType::eTimestamp)
                    .setQueryCount(frameCount * queriesPerFrame));
            mFrameTimestampPeriodNs = props.limits.timestampPeriod;
            mFrameTimingSlotPending.assign(frameCount, 0);
            mFrameTimingSlotStageCount.assign(frameCount, 0);
        }
        catch (const vk::SystemError&)
        {
            mFrameTimestampPool     = nullptr;
            mFrameTimestampPeriodNs = 0.f;
            mFrameTimingSlotPending.clear();
            mFrameTimingSlotStageCount.clear();
        }
    }

    void Renderer::Impl::destroyFrameTimestampPool()
    {
        if (mFrameTimestampPool && mDevice)
        {
            mDevice->Get().destroyQueryPool(mFrameTimestampPool);
            mFrameTimestampPool = nullptr;
        }
        mFrameTimestampPeriodNs = 0.f;
        mFrameTimingSlotPending.clear();
        mFrameTimingSlotStageCount.clear();
        mLastFrameGpuTiming = {};
    }

    void Renderer::Impl::writeFrameTimestamp(
        const vk::CommandBuffer commandBuffer, const std::uint32_t queryIndex,
        const vk::PipelineStageFlagBits stage) const
    {
        if (!mFrameTimestampPool)
            return;
        commandBuffer.writeTimestamp(stage, mFrameTimestampPool, queryIndex);
    }

    std::uint32_t Renderer::Impl::frameTimestampBase(
        const std::uint32_t frameIndex) const
    {
        return frameIndex * kMaxFrameGpuStages * kTimestampsPerStage;
    }

    bool Renderer::Impl::PollFrameGpuTiming(FrameGpuTimingSample& out)
    {
        out = mLastFrameGpuTiming;
        return out.enabled;
    }

    Renderer::Impl::~Impl()
    {
        if (mEventManager)
            mUiContext.UnbindEvents(*mEventManager);
        if (mRecordingId != 0)
        {
            mDevice->AbandonRecording(mRecordingId);
            mRecordingId = 0;
        }
        mDevice->WaitIdle();

        destroyFrameTimestampPool();
        mCompute.reset();
        mComputeHost.reset();
        mShaderPasses.reset();

        mDevice->Get().destroySampler(mCompositeSampler);
        mDevice->Get().destroySampler(mCompositeDepthSampler);
        mBloomFallbackImage.reset();
        mSsaoPass.reset();
        mTranslucentPass.reset();
        mBillboardPass.reset();
        mUiPass.reset();
        mAutoExposurePass.reset();
        mVolumetricPass.reset();
        mCloudPass.reset();
        mSsrPass.reset();
        mBloomPass.reset();
        mMotionBlurPass.reset();
        mCompositePass.reset();
        mSwapChain.reset();
        mSurface.reset();
        mDeferredPass.reset();
        mCommandPool.reset();
        mDevice.reset();
        mInstance.reset();
    }

    skr::Arc<ComputeContext> Renderer::Impl::GetCompute()
    {
        if (!mCompute)
        {
            mComputeHost = skr::MakeArc<ComputeHost>(
                mDevice, mServiceProvider, mWindowOptions->frameCount);
            mCompute = skr::MakeArc<ComputeContext>(mComputeHost);
        }
        return mCompute;
    }

    bool Renderer::Impl::deferWhileRecording(std::function<void()> call)
    {
        if (!isRecordingFrame())
            return false;
        mDeferredCalls.push_back(std::move(call));
        return true;
    }

    void Renderer::Impl::abandonFrame()
    {
        mDevice->AbandonRecording(mRecordingId);
        mRecordingId = 0;
        mUIPassOpen  = false;
        if (std::exchange(mSceneRecorded, false))
        {
            // The stages track image layouts on the CPU, for commands that
            // will never run: start their resources over.
            mDevice->WaitIdle();
            rebuildSceneResources();
        }
    }

    void Renderer::Impl::RebuildSwapChain()
    {
        if (deferWhileRecording([this] { RebuildSwapChain(); }))
            return;

        // Resizes and shader hot reload both end here.
        if (mComputeHost)
            mComputeHost->Reload();

        mDevice->WaitIdle();

        // Minimizing can make a present or acquire report "out of date"
        // while the surface is already 0x0, where no swapchain can exist.
        const auto surfaceSize = mSurface->QueryExtent();
        mSwapChainStale = surfaceSize.width == 0 || surfaceSize.height == 0;
        if (mSwapChainStale)
            return;

        const auto previous = mSwapChain;
        mSwapChain = mServiceProvider->GetService<SwapChainBuilder>()->Build(
            previous ? previous->Get() : vk::SwapchainKHR {});
        if (previous)
            mSwapChain->SetCurrentFrameIndex(previous->GetCurrentFrameIndex());

        createFrameTimestampPool();

        // DebugOverlay / ImGui path uses SetViewportTarget as the fullscreen
        // output. Always match the new drawable size — the previous
        // "was tracking swapchain" heuristic could leave the RT stuck at
        // the old extent so the world and ScreenUi never resized.
        if (mViewportTarget)
        {
            const auto extent = mSwapChain->GetExtent();
            const auto cur =
                mOutputTarget ? mOutputTarget->GetExtent() : vk::Extent2D {};
            if (extent.width > 0 && extent.height > 0 &&
                (cur.width != extent.width || cur.height != extent.height))
            {
                auto target =
                    mServiceProvider->GetService<RenderTargetBuilder>()
                        ->SetWidth(extent.width)
                        .SetHeight(extent.height)
                        .Build();
                if (target)
                {
                    mViewportTarget = target;
                    mOutputTarget   = target;
                }
            }
        }

        rebuildSceneResources();
    }

    vk::Extent2D Renderer::Impl::getOutputExtent() const
    {
        if (mOutputTarget)
            return mOutputTarget->GetExtent();
        return mSwapChain->GetExtent();
    }

    float Renderer::Impl::outputAspect() const
    {
        const auto extent = getOutputExtent();
        if (extent.width == 0 || extent.height == 0)
            return 16.0f / 9.0f;
        return static_cast<float>(extent.width) /
               static_cast<float>(extent.height);
    }

    void Renderer::Impl::fitProjectionsToOutput()
    {
        // The vertical field of view stays; only x follows the proportion.
        // projection[1][1] is negated (see MakeProjection).
        const float x =
            std::abs(mUnjitteredProjection.projection[1][1]) / outputAspect();
        mUnjitteredProjection.projection[0][0] = x;
        mCurrentProjection.projection[0][0]    = x;
    }

    vk::Extent2D Renderer::Impl::getRenderExtent() const
    {
        return mRenderExtent;
    }

    vk::Extent2D Renderer::Impl::computeRenderExtent() const
    {
        const auto output = getOutputExtent();
        const auto kind   = mWindowOptions->upscaler;
        if (!UpscalerAvailable(kind))
            return output;

        const auto upscaler = CreateUpscaler(
            kind, mDevice, *mServiceProvider,
            HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ),
            mWindowOptions->frameCount, mWindowOptions->upscalerQuality);
        if (!upscaler)
            return output;

        const auto render = upscaler->QueryRenderExtent(
            { output.width, output.height }, mWindowOptions->upscalerQuality);
        return { std::max<std::uint32_t>(render.width, 1u),
                 std::max<std::uint32_t>(render.height, 1u) };
    }

    void Renderer::Impl::rebuildSceneResources()
    {
        mRenderExtent = computeRenderExtent();
        // The output may have a new proportion and the app may not touch the
        // camera again.
        fitProjectionsToOutput();
        auto extent   = getRenderExtent();
        extent.width  = std::max<std::uint32_t>(extent.width, 1);
        extent.height = std::max<std::uint32_t>(extent.height, 1);

        mPrevViewProjection           = Mat4(1.0f);
        mPrevUnjitteredViewProjection = Mat4(1.0f);

        auto ctx = makeFrameContext();
        for (auto& stage : mFrameStages)
            stage->Rebuild(ctx, *mServiceProvider);

        if (!HasFlag(mWindowOptions->renderFlags, RenderFlags::Ssao))
        {
            if (!mSsaoFallbackImage)
                mSsaoFallbackImage = createSsaoFallbackImage();
        }
        else
            mSsaoFallbackImage.reset();

        resizePickPass(extent);
        if (mIndirectDraw)
            mIndirectDraw->ResizeHiZ(extent);
    }

    void Renderer::Impl::registerDefaultFrameStages()
    {
        mFrameStages = {
            skr::MakeArc<GpuAnimFrameStage>(),
            skr::MakeArc<PickFrameStage>(),
            skr::MakeArc<DeferredGeometryFrameStage>(),
            skr::MakeArc<ComputeFrameStage>(ComputeStage::AfterDepth),
            skr::MakeArc<SsaoFrameStage>(),
            skr::MakeArc<LightCullFrameStage>(),
            skr::MakeArc<VirtualShadowFrameStage>(),
            skr::MakeArc<VolumetricFrameStage>(),
            skr::MakeArc<LightingFrameStage>(),
            skr::MakeArc<SsrFrameStage>(),
            skr::MakeArc<ComputeFrameStage>(ComputeStage::AfterLighting),
            skr::MakeArc<ShaderPassFrameStage>(PassStage::AfterLighting),
            skr::MakeArc<MotionBlurFrameStage>(),
            skr::MakeArc<TranslucentFrameStage>(),
            skr::MakeArc<BillboardVfxFrameStage>(),
            skr::MakeArc<ShaderPassFrameStage>(PassStage::AfterTransparency),
            skr::MakeArc<ComputeFrameStage>(ComputeStage::BeforePostProcess),
            skr::MakeArc<UpscaleFrameStage>(),
            skr::MakeArc<AutoExposureFrameStage>(),
            skr::MakeArc<BloomFrameStage>(),
            skr::MakeArc<CompositeFrameStage>(),
            skr::MakeArc<BillboardUiFrameStage>(),
            skr::MakeArc<ModelPreviewFrameStage>(),
            skr::MakeArc<ScreenUiFrameStage>(),
            skr::MakeArc<DebugDrawFrameStage>(),
        };
    }

    namespace
    {
        template <typename Handle>
        void* VkHandlePtr(Handle handle)
        {
            return reinterpret_cast<void*>(handle);
        }

        GpuImageRef MakeGpuImageRef(const skr::Arc<Image>& image,
                                    std::uint32_t width, std::uint32_t height,
                                    vk::Sampler sampler = {})
        {
            if (!image)
                return {};
            return GpuImageRef(
                VkHandlePtr(static_cast<VkImage>(image->GetImage())),
                VkHandlePtr(static_cast<VkImageView>(image->GetImageView())),
                sampler ? VkHandlePtr(static_cast<VkSampler>(sampler))
                        : nullptr,
                width, height);
        }
    } // namespace

    RenderFrameContext Renderer::Impl::makeFrameContext()
    {
        RenderFrameContext ctx;
        ctx.commandPool      = mCommandPool;
        ctx.swapChain        = mSwapChain;
        ctx.options          = mWindowOptions;
        const auto vkExtent  = getRenderExtent();
        ctx.renderExtent     = Extent2D { vkExtent.width, vkExtent.height };
        const auto outExtent = getOutputExtent();
        ctx.outputExtent     = Extent2D { outExtent.width, outExtent.height };
        ctx.frameIndex       = mSwapChain->GetCurrentFrameIndex();
        ctx.cameraNear       = mCameraNear;

        if (mCommandPool)
        {
            ctx.nativeCommandBuffer = VkHandlePtr(
                static_cast<VkCommandBuffer>(mCommandPool->GetCommandBuffer()));
            if (const auto& device = mCommandPool->GetDevice())
            {
                ctx.nativeDevice =
                    VkHandlePtr(static_cast<VkDevice>(device->Get()));
            }
        }

        ctx.projection                 = &mPreparedProjection;
        ctx.deferred                   = &mDeferredPass;
        ctx.ssaoPass                   = &mSsaoPass;
        ctx.translucent                = &mTranslucentPass;
        ctx.autoExposure               = &mAutoExposurePass;
        ctx.volumetric                 = &mVolumetricPass;
        ctx.ssr                        = &mSsrPass;
        ctx.bloom                      = &mBloomPass;
        ctx.motionBlur                 = &mMotionBlurPass;
        ctx.upscaler                   = &mUpscaler;
        ctx.sharpen                    = &mSharpen;
        ctx.velocityDilate             = &mVelocityDilate;
        ctx.jitterPixels               = &mJitterPixels;
        ctx.composite                  = &mCompositePass;
        ctx.compute                    = mComputeHost.get();
        ctx.shaderPasses               = mShaderPasses.get();
        ctx.debugDrawPass              = &mDebugDrawPass;
        ctx.billboardPass              = &mBillboardPass;
        ctx.billboardDraw              = &mBillboardDraw;
        ctx.uiPass                     = &mUiPass;
        ctx.uiDraw                     = &mUiDraw;
        ctx.uiLogicalScale             = &mUiLogicalScale;
        ctx.gpuAnim                    = &mGpuAnimPass;
        ctx.indirectDraw               = mIndirectDraw.get();
        ctx.shadow                     = &mShadowPass;
        ctx.pick                       = &mPickPass;
        ctx.lights                     = &mLightService;
        ctx.bloomFallbackImage         = &mBloomFallbackImage;
        ctx.ssaoFallbackImage          = &mSsaoFallbackImage;
        ctx.compositeSampler           = &mCompositeSampler;
        ctx.outputTarget               = &mOutputTarget;
        ctx.pickRequested              = &mPickRequested;
        ctx.pickX                      = &mPickX;
        ctx.pickY                      = &mPickY;
        ctx.pickAwaitingReadback       = &mPickAwaitingReadback;
        ctx.drawPipelineLayoutOverride = &mDrawPipelineLayoutOverride;
        mCachedUsedTechniqueMask =
            mIndirectDraw ? mIndirectDraw->UsedTechniqueMask() : 0x1u;
        ctx.usedTechniqueMask = &mCachedUsedTechniqueMask;

        const auto w = ctx.renderExtent.width;
        const auto h = ctx.renderExtent.height;
        if (mDeferredPass)
        {
            skr::Arc<Image> hdr =
                mDeferredPass->GetSceneColorImage(ctx.frameIndex);
            if (mTranslucentPass)
            {
                if (auto img = mTranslucentPass->GetSceneWithTranslucency(
                        ctx.frameIndex))
                    hdr = img;
            }
            ctx.sceneColor = MakeGpuImageRef(hdr, w, h);
            ctx.depth      = MakeGpuImageRef(
                mDeferredPass->GetDepthImage(ctx.frameIndex), w, h);
            ctx.albedo = MakeGpuImageRef(
                mDeferredPass->GetAlbedoImage(ctx.frameIndex), w, h);
            ctx.normal = MakeGpuImageRef(
                mDeferredPass->GetNormalImage(ctx.frameIndex), w, h);
            ctx.pbr = MakeGpuImageRef(
                mDeferredPass->GetPbrImage(ctx.frameIndex), w, h);
            ctx.velocity = MakeGpuImageRef(
                mDeferredPass->GetVelocityImage(ctx.frameIndex), w, h);
        }
        if (mSsaoPass)
        {
            const auto ssaoExtent =
                ScaledExtent(vkExtent, mWindowOptions->ssaoResolutionDivisor);
            ctx.ssao = MakeGpuImageRef(mSsaoPass->GetOutputImage(),
                                       ssaoExtent.width, ssaoExtent.height);
        }
        else if (mSsaoFallbackImage)
        {
            ctx.ssao = MakeGpuImageRef(mSsaoFallbackImage, 1, 1);
        }

        ctx.ExecuteDraws =
            [this](bool bindMaterials, std::uint32_t techniqueFilter) {
                ExecuteDrawCommands(bindMaterials, techniqueFilter);
            };
        ctx.DispatchCull = [this](const Mat4& viewProj, CullMode mode,
                                  std::uint32_t techniqueFilter) {
            DispatchCull(viewProj, mode, techniqueFilter);
        };
        ctx.executePickDraws = [this]() { ExecutePickDrawCommands(); };
        ctx.dispatchCullBatch =
            [this](const std::span<const CullRequest> requests) {
                DispatchCullBatch(requests);
            };
        ctx.drawImpostors = [this]() {
            if (!mIndirectDraw || !mDeferredPass || !mSwapChain)
                return;
            mDeferredPass->DrawImpostors(
                mCommandPool, mSwapChain->GetCurrentFrameIndex(),
                mIndirectDraw->GetImpostorDraw());
        };
        ctx.buildHiZ = [this]() {
            if (!mIndirectDraw || !mDeferredPass || !mSwapChain)
                return;
            mIndirectDraw->BuildHiZ(
                mDeferredPass->GetDepthImage(
                    mSwapChain->GetCurrentFrameIndex()),
                HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ));
        };
        ctx.beginComposite =
            [this](std::uint32_t frameIndex, const skr::Arc<Image>& scene,
                   bool tonemapHdr) {
                beginComposite(frameIndex, scene, tonemapHdr);
            };
        ctx.commitPrevViewProjection = [this]() { commitPrevViewProjection(); };
        ctx.resizePickPass           = [this](vk::Extent2D extent) {
            resizePickPass(extent);
        };
        ctx.createSsaoFallback = [this]() { return createSsaoFallbackImage(); };
        ctx.drawDebugOverlay   = [this]() {
            if (!mDebugDrawEnabled || !mDebugDrawPass || mDebugDraw.Empty())
                return;
            const Mat4 viewProj =
                mCurrentProjection.projection * mCurrentProjection.view;
            mDebugDrawPass->Draw(mSwapChain, mCommandPool,
                                 mDebugDraw.Vertices(), viewProj);
        };
        ctx.recordModelPreviews = [this]() {
            mModelPreviews.ForEach([&](UiModelPreview* preview) {
                preview->Record(mCommandPool, mSwapChain,
                                mSwapChain->GetCurrentFrameIndex());
            });
        };
        return ctx;
    }

    skr::Arc<Image> Renderer::Impl::createSolidImage(
        const std::uint8_t (&rgba)[4]) const
    {
        std::uint8_t texel[4] = { rgba[0], rgba[1], rgba[2], rgba[3] };
        auto         staging =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Staging)
                .SetSize(sizeof(texel))
                .SetData(texel)
                .Build();

        return mServiceProvider->GetService<ImageBuilder>()
            ->SetUsage(ImageUsage::Texture)
            .SetFormat(vk::Format::eR8G8B8A8Unorm)
            .SetWidth(1)
            .SetHeight(1)
            .SetChannels(4)
            .SetStagingBuffer(staging)
            .SetData(texel)
            .Build();
    }

    skr::Arc<Image> Renderer::Impl::createSsaoFallbackImage() const
    {
        return createSolidImage({ 255, 255, 255, 255 });
    }

    skr::Arc<Image> Renderer::Impl::compositeBloomImage(
        const std::uint32_t frameIndex) const
    {
        if (mBloomPass &&
            !IsDeferredDebugActive(mWindowOptions->deferredDebugView) &&
            HasFlag(mWindowOptions->renderFlags, RenderFlags::Bloom))
        {
            if (auto up = mBloomPass->GetBloomUpImage(frameIndex))
                return up;
        }
        return mBloomFallbackImage;
    }

    ShaderPassHost& Renderer::Impl::passHost()
    {
        if (!mShaderPasses)
            mShaderPasses = std::make_unique<ShaderPassHost>(
                mDevice, mServiceProvider, mWindowOptions->frameCount);
        return *mShaderPasses;
    }

    void Renderer::Impl::updatePassFrame()
    {
        const auto  camera = prepareDeferredProjection(mCurrentProjection);
        const auto  extent = getRenderExtent();
        const float time   = GetPassTime();
        auto&       frame  = mShaderPasses->frame;
        frame.viewProj     = camera.projection * camera.view;
        frame.invViewProj  = Inverse(frame.viewProj);
        frame.motionViewProj =
            camera.renderParams.y > 0.5f ? frame.viewProj
                                         : camera.unjitteredViewProjection;
        frame.prevViewProj = camera.prevViewProjection;
        frame.cameraPos    = Vec3(Inverse(camera.view)[3]);
        frame.time         = time;
        frame.prevTime     = mPrevPassTime;
        frame.renderSize   = Vec2(static_cast<float>(extent.width),
                                  static_cast<float>(extent.height));
        frame.reverseZ =
            HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                ? 1u
                : 0u;
        mPrevPassTime = time;
        mShaderPasses->SetFrameSeconds(mFrameTimeDeltaMs * 0.001f);
    }

    bool Renderer::Impl::AddPass(const skr::Arc<ShaderPassBase>& pass)
    {
        passHost();
        mDevice->WaitIdle();
        auto ctx = makeFrameContext();
        return mShaderPasses->Add(pass, ctx);
    }

    void Renderer::Impl::RemovePass(const skr::Arc<ShaderPassBase>& pass)
    {
        if (deferWhileRecording([this, pass] { RemovePass(pass); }))
            return;

        if (mShaderPasses)
            mShaderPasses->Remove(pass);
    }

    bool Renderer::Impl::AddQuery(const skr::Arc<ComputeQueryBase>& query)
    {
        return passHost().Add(query);
    }

    void Renderer::Impl::RemoveQuery(const skr::Arc<ComputeQueryBase>& query)
    {
        if (deferWhileRecording([this, query] { RemoveQuery(query); }))
            return;

        if (mShaderPasses)
            mShaderPasses->Remove(query);
    }

    void Renderer::Impl::SetPassTime(const float seconds)
    {
        mPassTime = seconds;
    }

    Vec2 Renderer::Impl::windDirection() const
    {
        const float length = std::sqrt(mWind.direction.x * mWind.direction.x +
                                       mWind.direction.y * mWind.direction.y);
        return length > 1e-4f ? Vec2(mWind.direction.x / length,
                                     mWind.direction.y / length)
                              : Vec2(1.0f, 0.0f);
    }

    void Renderer::Impl::advanceWind(const float seconds)
    {
        const Vec2 direction = windDirection();
        mPrevWindOffset      = mWindOffset;
        mPrevWindClock       = mWindClock;
        mWindOffset.x += direction.x * mWind.speed * seconds;
        mWindOffset.y += direction.y * mWind.speed * seconds;
        mCloudOffset.x += direction.x * mClouds.speed * seconds;
        mCloudOffset.y += direction.y * mClouds.speed * seconds;
        mWindClock += seconds;
    }

    float Renderer::Impl::GetPassTime() const
    {
        if (mPassTime)
            return *mPassTime;
        return std::chrono::duration<float>(
                   std::chrono::steady_clock::now() - mPassClock)
            .count();
    }

    bool Renderer::Impl::InsertFrameStage(const char*   beforeName,
                                          FrameStagePtr stage)
    {
        if (!stage || !beforeName)
            return false;

        const auto it =
            std::ranges::find_if(mFrameStages, [&](const FrameStagePtr& s) {
                return std::strcmp(s->Name(), beforeName) == 0;
            });
        if (it == mFrameStages.end())
            return false;

        if (deferWhileRecording([this, name = std::string(beforeName), stage] {
                InsertFrameStage(name.c_str(), stage);
            }))
            return true;

        mDevice->WaitIdle();

        auto ctx = makeFrameContext();
        stage->Rebuild(ctx, *mServiceProvider);
        mFrameStages.insert(it, std::move(stage));
        return true;
    }

    bool Renderer::Impl::ReplaceFrameStage(const char*   name,
                                           FrameStagePtr stage)
    {
        if (!stage || !name)
            return false;

        const auto it =
            std::ranges::find_if(mFrameStages, [&](const FrameStagePtr& s) {
                return std::strcmp(s->Name(), name) == 0;
            });
        if (it == mFrameStages.end())
            return false;

        if (deferWhileRecording([this, target = std::string(name), stage] {
                ReplaceFrameStage(target.c_str(), stage);
            }))
            return true;

        // Replacing a stage destroys the old one's GPU resources; wait for the
        // GPU before the old stage is torn down and the new one is rebuilt.
        mDevice->WaitIdle();

        *it      = std::move(stage);
        auto ctx = makeFrameContext();
        (*it)->Rebuild(ctx, *mServiceProvider);
        return true;
    }

    void Renderer::Impl::resizePickPass(const vk::Extent2D extent)
    {
        if (!mPickPass || extent.width == 0 || extent.height == 0)
        {
            return;
        }

        if (mPickPass->GetExtent().width == extent.width &&
            mPickPass->GetExtent().height == extent.height)
        {
            return;
        }

        auto colorImage =
            mServiceProvider->GetService<ImageBuilder>()
                ->SetUsage(ImageUsage::Color)
                .SetFormat(vk::Format::eR32Uint)
                .SetWidth(extent.width)
                .SetHeight(extent.height)
                .SetSamples(vk::SampleCountFlagBits::e1)
                .Build();

        auto depthImage =
            mServiceProvider->GetService<ImageBuilder>()
                ->SetUsage(ImageUsage::Depth)
                .SetFormat(mPhysicalDevice->GetDepthFormat(
                    mWindowOptions->depthPrecision))
                .SetWidth(extent.width)
                .SetHeight(extent.height)
                .SetSamples(vk::SampleCountFlagBits::e1)
                .Build();

        mPickPass->Resize(extent, colorImage, depthImage);
    }

    void Renderer::Impl::SetShadowQuality(const ShadowQuality quality)
    {
        ApplyShadowQuality(*mWindowOptions, quality);
        if (mLightService)
            mLightService->SetRenderFlags(
                LightServiceRenderFlags(*mWindowOptions));
    }

    void Renderer::Impl::SetSsaoQuality(const SsaoQuality quality)
    {
        if (deferWhileRecording([this, quality] { SetSsaoQuality(quality); }))
            return;

        if (mSsaoQuality == quality)
            return;

        const bool wasEnabled =
            HasFlag(mWindowOptions->renderFlags, RenderFlags::Ssao);
        const auto previousDivisor = mWindowOptions->ssaoResolutionDivisor;
        ApplySsaoQuality(*mWindowOptions, quality);
        mSsaoQuality = quality;

        const bool isEnabled =
            HasFlag(mWindowOptions->renderFlags, RenderFlags::Ssao);
        const bool enabledChanged = wasEnabled != isEnabled;
        const bool divisorChanged =
            previousDivisor != mWindowOptions->ssaoResolutionDivisor;
        if (!enabledChanged && !divisorChanged)
            return;

        mDevice->WaitIdle();
        rebuildSceneResources();
    }

    void Renderer::Impl::SetDeferredDebugView(const DeferredDebugView view)
    {
        mWindowOptions->deferredDebugView = view;
    }

    void Renderer::Impl::SetSsaoRadius(const float radius)
    {
        mWindowOptions->ssaoRadius = std::max(0.0f, radius);
    }

    void Renderer::Impl::SetSsaoBias(const float bias)
    {
        mWindowOptions->ssaoBias = std::max(0.0f, bias);
    }

    void Renderer::Impl::SetSsaoPower(const float power)
    {
        mWindowOptions->ssaoPower = std::max(0.0f, power);
    }

    void Renderer::Impl::SetSsaoIntensity(const float intensity)
    {
        mWindowOptions->ssaoIntensity = std::max(0.0f, intensity);
    }

    void Renderer::Impl::SetBloomQuality(const BloomQuality quality)
    {
        if (deferWhileRecording([this, quality] { SetBloomQuality(quality); }))
            return;

        if (mBloomQuality == quality)
            return;

        // Medium and High share a divisor but have different level counts.
        ApplyBloomQuality(*mWindowOptions, quality);
        mBloomQuality = quality;

        mDevice->WaitIdle();
        rebuildSceneResources();
    }

    void Renderer::Impl::SetUpscaler(const UpscalerKind kind)
    {
        if (deferWhileRecording([this, kind] { SetUpscaler(kind); }))
            return;

        if (mWindowOptions->upscaler == kind)
            return;

        // UpscaleFrameStage::Rebuild recreates the backend from the option.
        mDevice->WaitIdle();
        mWindowOptions->upscaler = kind;
        rebuildSceneResources();
    }

    void Renderer::Impl::SetUpscalerQuality(const UpscalerQuality quality)
    {
        if (deferWhileRecording([this, quality] {
                SetUpscalerQuality(quality);
            }))
            return;

        if (mWindowOptions->upscalerQuality == quality)
            return;

        mDevice->WaitIdle();
        mWindowOptions->upscalerQuality = quality;
        rebuildSceneResources();
    }

    void Renderer::Impl::SetSharpness(const float sharpness)
    {
        // Read per frame by the sharpen pass: no scene rebuild needed.
        mWindowOptions->sharpness = std::clamp(sharpness, 0.0f, 1.0f);
    }

    void Renderer::Impl::SetOutputTarget(const skr::Arc<RenderTarget>& target)
    {
        if (deferWhileRecording([this, target] { SetOutputTarget(target); }))
            return;

        mDevice->WaitIdle();
        mOutputTarget = target;
        rebuildSceneResources();
    }

    void Renderer::Impl::ClearOutputTarget()
    {
        if (deferWhileRecording([this] { ClearOutputTarget(); }))
            return;

        mDevice->WaitIdle();
        mOutputTarget.reset();
        mViewportTarget.reset();
        rebuildSceneResources();
    }

    void Renderer::Impl::beginUIPass()
    {
        mCompositePass->Begin(
            mSwapChain, mCommandPool,
            ToVkClearValue(mWindowOptions->clearColor), DebugLabel::UI);

        const auto extent        = mSwapChain->GetExtent();
        const auto commandBuffer = mCommandPool->GetCommandBuffer();

        auto viewport =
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

        mUIPassOpen = true;
    }

    void Renderer::Impl::beginComposite(const std::uint32_t    frameIndex,
                                        const skr::Arc<Image>& sceneImage,
                                        const bool             tonemapHdr)
    {
        // Debug views are not a rendered frame: leave their sky alone.
        const bool fillSky = tonemapHdr && mDeferredPass;

        // Volumetric clouds, recorded before the composite pass begins. Off
        // releases the pass; the composite then samples the 1x1 fallback.
        skr::Arc<Image> cloudImage;
        if (!mClouds.enabled)
        {
            mCloudPass.reset();
        }
        else if (fillSky)
        {
            const auto depth = mDeferredPass->GetDepthImage(frameIndex);
            if (depth)
            {
                if (!mCloudPass)
                    mCloudPass =
                        mServiceProvider->GetService<CloudPassBuilder>()->Build(
                            mCommandPool);

                CloudUniforms cloud {};
                cloud.invViewProjection = Inverse(
                    mCurrentProjection.projection * mCurrentProjection.view);
                cloud.cameraPosition = Inverse(mCurrentProjection.view)[3];
                // skySunIntensity only sizes the sky's sun disc (0 by
                // default); the clouds are lit by the sun either way.
                cloud.sunDirection =
                    Vec4(mWindowOptions->skySunDirection,
                         std::max(1.0f, mWindowOptions->skySunIntensity));
                if (mWindowOptions->lightUnits == LightUnits::Physical &&
                    mLightService)
                {
                    const auto sun = LightServiceGpu::GetSun(*mLightService);
                    const auto lit = sun.value_or(LightServiceGpu::Sun {});
                    cloud.sunDirection = Vec4(lit.toSun, sun ? 1.0f : 0.0f);
                    cloud.sunLight     = Vec4(lit.illuminance, 1.0f);
                }
                cloud.zenith  = Vec4(mWindowOptions->skyZenithColor,
                                     mWindowOptions->skyIntensity);
                cloud.horizon = Vec4(mWindowOptions->skyHorizonColor, 0.0f);
                cloud.layer   = Vec4(mClouds.altitude, mClouds.thickness,
                                     mClouds.coverage, mClouds.density);
                cloud.shaping = Vec4(
                    mClouds.scale, mClouds.detail,
                    static_cast<float>(
                        std::clamp<std::uint32_t>(mClouds.steps, 8u, 128u)),
                    HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                        ? 1.0f
                        : 0.0f);
                cloud.tint = Vec4(mClouds.color, 1.0f);
                cloud.distribution =
                    Vec4(mClouds.clusterExponent, mClouds.minSize,
                         mClouds.maxSize, mClouds.clumping);
                const auto regionCount = mCloudRegions.size();
                float      fadeStart   = -1.0f;
                if (mLightService &&
                    HasFlag(mWindowOptions->renderFlags, RenderFlags::Fog))
                {
                    const auto f = mLightService->GetFogSettings();
                    if (f.skyFadeEnd > f.skyFadeStart)
                        fadeStart = f.skyFadeStart;
                }
                cloud.weather =
                    Vec4(mClouds.type, static_cast<float>(mClouds.seed),
                         static_cast<float>(regionCount), fadeStart);
                for (std::size_t i = 0; i < regionCount; ++i)
                {
                    const auto& r    = mCloudRegions[i];
                    cloud.regions[i] = {
                        .area =
                            Vec4(r.center.x, r.center.y, r.radius, r.falloff),
                        .values = Vec4(r.coverage, r.density, r.type, 0.0f),
                    };
                }
                cloud.drift = Vec4(mCloudOffset.x, mCloudOffset.y, 0.0f, 0.0f);

                mCloudPass->Resize(getRenderExtent());
                mCloudPass->Execute(mCommandPool, frameIndex,
                                    depth->GetImageView(),
                                    mCompositeDepthSampler, cloud);
                cloudImage = mCloudPass->GetOutputImage(frameIndex);
            }
        }
        mCompositePass->SetCloudImage(frameIndex, cloudImage);
        mCompositePass->SetBackgroundShare(
            frameIndex, fillSky && mTranslucentPass
                            ? mTranslucentPass->GetBackgroundShare(frameIndex)
                            : skr::Arc<Image> {});

        mCompositePass->UpdateDescriptorSet(
            frameIndex, sceneImage, compositeBloomImage(frameIndex),
            mCompositeSampler,
            fillSky ? mDeferredPass->GetDepthImage(frameIndex) : nullptr,
            mCompositeDepthSampler);

        // Procedural sky (where the deferred depth is empty) and sky fade
        // (far geometry dissolving into that sky). Both off = zeroed uniforms.
        SkyUniforms sky {};
        const bool  procedural =
            fillSky && mWindowOptions->skyMode == SkyMode::Procedural;

        FogSettings fog {};
        if (fillSky && mLightService &&
            HasFlag(mWindowOptions->renderFlags, RenderFlags::Fog))
            fog = mLightService->GetFogSettings();
        const bool fade = fog.skyFadeEnd > fog.skyFadeStart;

        // The same height fog as the geometry, applied to the sky and clouds.
        // `fog` stays zeroed unless the sky is filled and fog is on.
        const bool skyFog =
            fog.density > 0.0f && fillSky && mLightService &&
            HasFlag(mWindowOptions->renderFlags, RenderFlags::Fog);
        if (procedural || fade || skyFog)
        {
            sky.invViewProjection = Inverse(
                mCurrentProjection.projection * mCurrentProjection.view);
            sky.params.y =
                HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                    ? 1.0f
                    : 0.0f;
        }
        if (procedural)
        {
            sky.zenith       = Vec4(mWindowOptions->skyZenithColor,
                                    mWindowOptions->skyIntensity);
            sky.horizon      = Vec4(mWindowOptions->skyHorizonColor, 0.0f);
            sky.ground       = Vec4(mWindowOptions->skyGroundColor, 0.0f);
            sky.sunDirection = Vec4(mWindowOptions->skySunDirection,
                                    mWindowOptions->skySunIntensity);
            sky.params.x     = 1.0f;
        }
        if (fade)
        {
            sky.params.z       = fog.skyFadeStart;
            sky.params.w       = fog.skyFadeEnd;
            sky.cameraPosition = Inverse(mCurrentProjection.view)[3];
        }
        if (skyFog)
        {
            sky.fogParams = Vec4(fog.density, fog.heightFalloff, fog.baseHeight,
                                 fog.distanceStart);
            sky.fogColor  = Vec4(fog.color, fog.sunInScatter);
            sky.fogSun    = Vec4(mWindowOptions->skySunDirection, 0.0f);
            sky.cameraPosition = Inverse(mCurrentProjection.view)[3];
        }
        if (mWindowOptions->lightUnits == LightUnits::Physical && mLightService)
        {
            // The directional light is the sun of the disc and the fog.
            const auto sun = LightServiceGpu::GetSun(*mLightService);
            if (sun && procedural)
                sky.sunDirection =
                    Vec4(sun->toSun, mWindowOptions->skySunIntensity);
            if (sun && skyFog)
                sky.fogSun = Vec4(sun->toSun, sky.fogSun.w);
            const Vec3 illuminance = sun ? sun->illuminance : Vec3(0.0f);
            sky.sunColor =
                Vec4(illuminance / (4.0f * std::numbers::pi_v<float>), 0.0f);
        }
        sky.cameraPosition.w =
            mLightService ? mLightService->GetExposure() : 1.0f;
        mCompositePass->UpdateSky(frameIndex, sky);

        if (mOutputTarget)
        {
            mCompositePass->Begin(
                mOutputTarget->GetRenderPass(), mOutputTarget->GetFramebuffer(),
                mOutputTarget->GetExtent(), mCommandPool,
                ToVkClearValue(mWindowOptions->clearColor));
        }
        else
        {
            mCompositePass->Begin(mSwapChain, mCommandPool,
                                  ToVkClearValue(mWindowOptions->clearColor));
        }

        mCompositePass->BindPipeline(mCommandPool, frameIndex);
        mCompositePass->DrawFullscreenTriangle(
            mCommandPool, tonemapHdr ? 1.0f : 0.0f, mUiDraw.SceneBlur(),
            nullptr,
            HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ),
            fillSky ? &mWindowOptions->clearColor : nullptr);
        mCompositePass->End(mCommandPool);

        // Defer swapchain UI pass until BeginUI so BillboardUi can draw into
        // the offscreen viewport first (post-tonemap, no nested render pass).
    }

    vk::RenderPass Renderer::Impl::GetUIRenderPass()
    {
        return mCompositePass->GetRenderPass();
    }

    vk::CommandBuffer Renderer::Impl::GetCommandBuffer()
    {
        return mCommandPool->GetCommandBuffer();
    }

    void* Renderer::Impl::NativeCommandBuffer()
    {
        if (!mCommandPool)
            return nullptr;
        return reinterpret_cast<void*>(
            static_cast<VkCommandBuffer>(mCommandPool->GetCommandBuffer()));
    }

    void* Renderer::Impl::NativeDevice()
    {
        if (!mDevice)
            return nullptr;
        return reinterpret_cast<void*>(static_cast<VkDevice>(mDevice->Get()));
    }

    bool Renderer::Impl::BeginUI()
    {
        if (mUIPassOpen)
            return true;
        if (mFrameDropped || !mOutputTarget || !mCompositePass)
            return false;
        beginUIPass();
        return true;
    }

    void Renderer::Impl::EndUI()
    {
        if (!mUIPassOpen)
            return;
        mCompositePass->End(mCommandPool);
        mUIPassOpen = false;
    }

    ImGuiNativeHandles Renderer::Impl::GetImGuiNativeHandles()
    {
        ImGuiNativeHandles handles;
        if (!mInstance || !mPhysicalDevice || !mDevice || !mSwapChain ||
            !mCompositePass)
            return handles;

        handles.instance =
            reinterpret_cast<void*>(static_cast<VkInstance>(mInstance->Get()));
        handles.physicalDevice = reinterpret_cast<void*>(
            static_cast<VkPhysicalDevice>(mPhysicalDevice->Get()));
        handles.device =
            reinterpret_cast<void*>(static_cast<VkDevice>(mDevice->Get()));
        handles.graphicsQueue = reinterpret_cast<void*>(
            static_cast<VkQueue>(mDevice->GetGraphicsQueue()));
        handles.presentQueue = reinterpret_cast<void*>(
            static_cast<VkQueue>(mDevice->GetPresentQueue()));
        handles.renderPass = reinterpret_cast<void*>(
            static_cast<VkRenderPass>(GetUIRenderPass()));
        if (const auto family = mDevice->GetQueueFamilyIndices().graphicsFamily)
            handles.graphicsQueueFamily = *family;
        if (mSurface)
            handles.window = mSurface->NativeWindow();

        const auto extent  = mSwapChain->GetExtent();
        handles.viewWidth  = extent.width;
        handles.viewHeight = extent.height;
        handles.minImageCount =
            static_cast<std::uint32_t>(mSwapChain->GetFrameCount());
        return handles;
    }

    ImGuiViewportImage Renderer::Impl::GetViewportImage()
    {
        ImGuiViewportImage image;
        if (!mOutputTarget)
            return image;
        image.imageView = reinterpret_cast<void*>(
            static_cast<VkImageView>(mOutputTarget->GetColorImageView()));
        image.sampler = reinterpret_cast<void*>(
            static_cast<VkSampler>(mOutputTarget->GetSampler()));
        const auto extent = mOutputTarget->GetExtent();
        image.width       = extent.width;
        image.height      = extent.height;
        image.valid       = true;
        return image;
    }

    bool Renderer::Impl::PresentViewportOf(Impl& source)
    {
        if (&source == this || !source.mOutputTarget)
            return false;
        const auto surfaceExtent = mSurface->QueryExtent();
        if (surfaceExtent.width == 0 || surfaceExtent.height == 0)
            return false;
        const auto capabilities =
            mDevice->GetPhysicalDevice()
                ->QuerySwapChainSupport(mSurface->Get())
                .capabilities;
        if (!(capabilities.supportedUsageFlags &
              vk::ImageUsageFlagBits::eTransferDst))
            return false;

        BeginFrame();
        if (mFrameDropped)
        {
            Present();
            return false;
        }

        const auto commandBuffer = mCommandPool->GetCommandBuffer();
        const auto image         = source.mOutputTarget->GetColorImage();
        const auto from          = source.mOutputTarget->GetExtent();
        const auto to            = mSwapChain->GetExtent();
        const auto swapImage =
            mSwapChain->GetFrames()[mSwapChain->GetCurrentImageIndex()].image;

        const auto range = vk::ImageSubresourceRange(
            vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
        const auto barrier =
            [&](const vk::Image target, const vk::ImageLayout oldLayout,
                const vk::ImageLayout newLayout, const vk::AccessFlags src,
                const vk::AccessFlags dst) {
                return vk::ImageMemoryBarrier()
                    .setImage(target)
                    .setOldLayout(oldLayout)
                    .setNewLayout(newLayout)
                    .setSrcAccessMask(src)
                    .setDstAccessMask(dst)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setSubresourceRange(range);
            };

        // ColorAttachmentOutput as the source stage chains the swapchain
        // image with the acquire semaphore, and waits for the source
        // renderer's composite, submitted earlier on the same queue.
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eColorAttachmentOutput,
            vk::PipelineStageFlagBits::eTransfer, {}, {}, {},
            { barrier(image->GetImage(),
                      vk::ImageLayout::eShaderReadOnlyOptimal,
                      vk::ImageLayout::eTransferSrcOptimal,
                      vk::AccessFlagBits::eColorAttachmentWrite,
                      vk::AccessFlagBits::eTransferRead),
              barrier(swapImage, vk::ImageLayout::eUndefined,
                      vk::ImageLayout::eTransferDstOptimal, {},
                      vk::AccessFlagBits::eTransferWrite) });

        const auto layers = vk::ImageSubresourceLayers(
            vk::ImageAspectFlagBits::eColor, 0, 0, 1);
        const auto corner = [](const vk::Extent2D extent) {
            return std::array {
                vk::Offset3D(0, 0, 0),
                vk::Offset3D(static_cast<std::int32_t>(extent.width),
                             static_cast<std::int32_t>(extent.height), 1)
            };
        };
        commandBuffer.blitImage(
            image->GetImage(), vk::ImageLayout::eTransferSrcOptimal, swapImage,
            vk::ImageLayout::eTransferDstOptimal,
            vk::ImageBlit()
                .setSrcSubresource(layers)
                .setSrcOffsets(corner(from))
                .setDstSubresource(layers)
                .setDstOffsets(corner(to)),
            vk::Filter::eLinear);

        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eColorAttachmentOutput |
                vk::PipelineStageFlagBits::eFragmentShader,
            {}, {}, {},
            { barrier(image->GetImage(), vk::ImageLayout::eTransferSrcOptimal,
                      vk::ImageLayout::eShaderReadOnlyOptimal,
                      vk::AccessFlagBits::eTransferRead,
                      vk::AccessFlagBits::eShaderRead),
              barrier(swapImage, vk::ImageLayout::eTransferDstOptimal,
                      vk::ImageLayout::ePresentSrcKHR,
                      vk::AccessFlagBits::eTransferWrite, {}) });

        Present();
        return true;
    }

    bool Renderer::Impl::SetViewportTarget(const std::uint32_t width,
                                           const std::uint32_t height)
    {
        if (!mServiceProvider)
            return false;

        if (deferWhileRecording([this, width, height] {
                SetViewportTarget(width, height);
            }))
            return true;

        if (mOutputTarget && mOutputTarget->GetExtent().width == width &&
            mOutputTarget->GetExtent().height == height)
        {
            return true;
        }

        auto target = mServiceProvider->GetService<RenderTargetBuilder>()
                          ->SetWidth(width)
                          .SetHeight(height)
                          .Build();
        if (!target)
            return false;
        mViewportTarget = target;
        SetOutputTarget(target);
        return true;
    }

    void Renderer::Impl::SetVSync(const bool vSync)
    {
        if (deferWhileRecording([this, vSync] { SetVSync(vSync); }))
            return;

        if (HasFlag(mWindowOptions->windowFlags, WindowFlags::VSync) == vSync)
            return;
        SetFlag(mWindowOptions->windowFlags, WindowFlags::VSync, vSync);
        RebuildSwapChain();
    }

    void Renderer::Impl::SetWindowFlags(WindowFlags flags)
    {
        if (deferWhileRecording([this, flags] { SetWindowFlags(flags); }))
            return;

        if (mWindowOptions->windowFlags == flags)
            return;
        mWindowOptions->windowFlags = flags;
        RebuildSwapChain();
    }

    void Renderer::Impl::SetDrawDistance(const float drawDistance)
    {
        mWindowOptions->drawDistance = drawDistance;
        ClearProjections();
    }

    Mat4 Renderer::Impl::MakeProjection(const float fovRadians,
                                        const float aspect, const float near,
                                        const float far) const
    {
        const bool reverseZ =
            HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ);
        auto projection = reverseZ ? Perspective(fovRadians, aspect, far, near)
                                   : Perspective(fovRadians, aspect, near, far);
        projection[1][1] *= -1.f;

        return projection;
    }

    void Renderer::Impl::ClearProjections()
    {
        constexpr auto cameraPosition = Vec3(0.0f, 0.0f, -10.1f);
        constexpr auto cameraMatrix   = Mat4(1.0f);
        const auto     cameraForward =
            Vec3(Vec4(0.0f, 0.0f, 1.0f, 0.0) * cameraMatrix);
        const auto cameraRight =
            Normalize(Cross(Vec3(0.0f, 1.0f, 0.0f), cameraForward));
        const auto cameraUp = Normalize(Cross(cameraForward, cameraRight));

        // A 1 m near plane clipped geometry closer than a metre to the
        // camera, which is common indoors. 0.1 m keeps it visible.
        const auto near = 0.1f;
        const auto far  = mWindowOptions->drawDistance;

        auto projectionUniformBuffer = ProjectionUniformBuffer {
            .view = LookAt(cameraPosition, cameraPosition + cameraForward,
                           cameraUp),
            .projection =
                MakeProjection(Radians(45.0f), outputAspect(), near, far),
            .ambientLight = ambientUniform(
                mWindowOptions->ambientColor, mWindowOptions->ambientIntensity)
        };

        setUnjitteredProjection(projectionUniformBuffer);
        for (auto frameIndex = 0; frameIndex < mWindowOptions->frameCount;
             frameIndex++)
        {
            mDeferredPass->UpdateProjection(
                prepareDeferredProjection(mCurrentProjection), frameIndex);
        }
    }

    Mat4 Renderer::Impl::CalculateProjectionMatrix(const float near,
                                                   const float far) const
    {
        return MakeProjection(Radians(75.0f), outputAspect(), near, far);
    }

    ProjectionUniformBuffer Renderer::Impl::prepareDeferredProjection(
        const ProjectionUniformBuffer& source) const
    {
        auto upload = source;
        // The velocity shader picks the current matrix by renderParams.y, so
        // the previous one must be the same flavour.
        const bool jitteredMotion = velocityIncludesJitter();
        upload.prevViewProjection =
            jitteredMotion ? mPrevViewProjection
                           : mPrevUnjitteredViewProjection;
        upload.unjitteredViewProjection =
            mUnjitteredProjection.projection * mUnjitteredProjection.view;
        upload.renderParams.x =
            upscalerMipBias() + mWindowOptions->textureMipBias;
        upload.renderParams.y = jitteredMotion ? 1.0f : 0.0f;
        // Velocity is written in pixels of the render target (gbuffer.vert).
        const auto render     = getRenderExtent();
        upload.renderParams.z = static_cast<float>(render.width);
        upload.renderParams.w = static_cast<float>(render.height);

        const Vec2 direction = windDirection();
        upload.windParams =
            Vec4(direction.x, direction.y, mWind.strength, mWind.gustStrength);
        upload.windOffset = Vec4(
            mWindOffset.x, mWindOffset.y, mPrevWindOffset.x, mPrevWindOffset.y);
        upload.windExtra = Vec4(std::max(1.0f, mWind.gustSize),
                                mWind.turbulence, mWindClock, mPrevWindClock);
        return upload;
    }

    void Renderer::Impl::commitPrevViewProjection()
    {
        mPrevViewProjection =
            mCurrentProjection.projection * mCurrentProjection.view;
        mPrevUnjitteredViewProjection =
            mUnjitteredProjection.projection * mUnjitteredProjection.view;
        // The previous matrix carries this frame's jitter: keep it with it.
        mPrevJitterPixels = mJitterPixels;
        ++mJitterIndex;
    }

    bool Renderer::Impl::velocityIncludesJitter() const
    {
        return mUpscaler && mUpscaler->MotionIncludesJitter();
    }

    Vec2 Renderer::Impl::currentJitter() const
    {
        if (!mUpscaler || mWindowOptions->upscaler == UpscalerKind::None)
            return { 0.0f, 0.0f };
        const auto render     = getRenderExtent();
        const auto output     = getOutputExtent();
        const auto phaseCount = mUpscaler->JitterPhaseCount(
            Extent2D { render.width, render.height },
            Extent2D { output.width, output.height });
        return JitterPixels(mJitterIndex, phaseCount);
    }

    float Renderer::Impl::upscalerMipBias() const
    {
        if (!mUpscaler || mWindowOptions->upscaler == UpscalerKind::None)
            return 0.0f;
        const auto render = getRenderExtent();
        const auto output = getOutputExtent();
        if (render.width == 0 || output.width == 0)
            return 0.0f;
        return std::log2(static_cast<float>(render.width) /
                         static_cast<float>(output.width));
    }

    void Renderer::Impl::setUnjitteredProjection(
        const ProjectionUniformBuffer& camera)
    {
        mUnjitteredProjection = camera;
        mJitterPixels         = currentJitter();

        // A jump of more than kCameraCutDistance metres, or a turn of more
        // than kCameraCutAngleDegrees, in one update is a cut, not motion: the
        // upscaler's history would smear across it.
        constexpr float kCameraCutDistance     = 5.0f;
        constexpr float kCameraCutAngleDegrees = 30.0f;
        const auto      cameraToWorld          = Inverse(camera.view);
        const auto      cameraPosition         = Vec3(cameraToWorld[3]);
        // View space looks down -Z: the world forward is the negated Z axis.
        const auto cameraForward = Normalize(-Vec3(cameraToWorld[2]));
        if (mHasLastCameraPosition &&
            (Distance(cameraPosition, mLastCameraPosition) >
                 kCameraCutDistance ||
             Dot(cameraForward, mLastCameraForward) <
                 std::cos(Radians(kCameraCutAngleDegrees))))
            mResetUpscalerHistory = true;
        mLastCameraPosition    = cameraPosition;
        mLastCameraForward     = cameraForward;
        mHasLastCameraPosition = true;

        const auto extent  = getRenderExtent();
        mCurrentProjection = camera;
        ApplyJitter(mCurrentProjection.projection, mJitterPixels,
                    { static_cast<float>(extent.width),
                      static_cast<float>(extent.height) });
    }

    void Renderer::Impl::UpdateProjection(
        ProjectionUniformBuffer& projectionUniformBuffer)
    {
        // CPU state only: EndScene uploads it to this frame's slot.
        setUnjitteredProjection(projectionUniformBuffer);
    }

    void Renderer::Impl::setLightView(const Vec3& position, const Vec3& target)
    {
        const auto toTarget = target - position;
        mLightView          = LightView {
            position,
            Length(toTarget) > 1e-6f ? Normalize(toTarget)
                                     : Vec3(0.0f, 0.0f, 1.0f),
        };
    }

    void Renderer::Impl::UpdateCamera(const Vec3& position, const Vec3& target,
                                      const Vec3& up)
    {
        auto projectionUniformBuffer = mUnjitteredProjection;
        projectionUniformBuffer.view = LookAt(position, target, up);
        UpdateProjection(projectionUniformBuffer);

        setLightView(position, target);
    }

    void Renderer::Impl::UpdateCamera(
        const Vec3& position, const Vec3& target, const Vec3& up,
        const float fovRadians, const float nearPlane, const float farPlane)
    {
        auto projectionUniformBuffer = mUnjitteredProjection;
        projectionUniformBuffer.view = LookAt(position, target, up);
        projectionUniformBuffer.projection =
            MakeProjection(fovRadians, outputAspect(), nearPlane, farPlane);
        UpdateProjection(projectionUniformBuffer);

        mCameraNear = nearPlane;

        setLightView(position, target);
    }

    Vec4 Renderer::Impl::ambientUniform(const Vec3& color,
                                        const float intensity) const
    {
        // Lux in a Physical window, and albedo * E / pi nits leave a surface.
        return Vec4(color, mWindowOptions->lightUnits == LightUnits::Physical
                               ? intensity / std::numbers::pi_v<float>
                               : intensity);
    }

    void Renderer::Impl::SetAmbient(const Vec3& color, float intensity)
    {
        mUnjitteredProjection.ambientLight = ambientUniform(color, intensity);
        mCurrentProjection.ambientLight    = ambientUniform(color, intensity);
    }

    bool Renderer::Impl::SetReflectionProbe(const std::uint32_t    slot,
                                            const ReflectionProbe& probe)
    {
        if (!mServiceProvider ||
            !mServiceProvider->GetService<IBLService>()->SetProbe(slot, probe))
            return false;
        // Kept with the options so a rebuilt device bakes it again.
        mWindowOptions->reflectionProbes[slot] = probe;
        return true;
    }

    void Renderer::Impl::ClearReflectionProbe(const std::uint32_t slot)
    {
        if (!mServiceProvider || slot >= kMaxReflectionProbes)
            return;
        mServiceProvider->GetService<IBLService>()->ClearProbe(slot);
        mWindowOptions->reflectionProbes[slot].reset();
    }

    void Renderer::Impl::AddModelPreview(UiModelPreview* preview)
    {
        if (!preview)
            return;
        mModelPreviews.Add(preview);
    }

    void Renderer::Impl::RemoveModelPreview(UiModelPreview* preview)
    {
        if (!preview)
            return;
        mModelPreviews.Remove(preview);
    }

    vk::PipelineLayout Renderer::Impl::GetActivePipelineLayout() const
    {
        if (mDrawPipelineLayoutOverride)
            return mDrawPipelineLayoutOverride;
        return mDeferredPass->GetVertexPipelineLayout();
    }

    vk::RenderPass Renderer::Impl::GetActiveRenderPass() const
    {
        return mDeferredPass->GetRenderPass();
    }

    void Renderer::Impl::UpdateModel(const Mat4& model) const
    {
        auto layout = GetActivePipelineLayout();
        mCommandPool->GetCommandBuffer().pushConstants(
            layout, vk::ShaderStageFlagBits::eVertex, 0, sizeof(model), &model);
    }

    void Renderer::Impl::BeginSceneInstances()
    {
        if (mIndirectDraw)
            mIndirectDraw->BeginSceneInstances();
    }

    void Renderer::Impl::ReserveSceneInstances(const std::uint32_t count)
    {
        if (mIndirectDraw)
            mIndirectDraw->ReserveSceneInstances(count);
    }

    void Renderer::Impl::UploadSceneInstances(
        const std::span<const SceneInstanceUpload> uploads)
    {
        if (mIndirectDraw)
            mIndirectDraw->UploadSceneInstances(uploads);
    }

    void Renderer::Impl::EndSceneInstances()
    {
        if (mIndirectDraw)
        {
            mIndirectDraw->FinishSceneInstances();
            CommitSceneFrame();
        }
    }

    void Renderer::Impl::CommitSceneFrame()
    {
        // Outside BeginFrame..Present the current slot may still be in flight;
        // BeginFrame commits after waiting for it.
        if (mIndirectDraw && isRecordingFrame())
        {
            mIndirectDraw->CommitSceneFrame(mSwapChain->GetCurrentFrameIndex());
        }
    }

    void Renderer::Impl::SetCpuCulling(const bool enabled)
    {
        if (mIndirectDraw)
            mIndirectDraw->SetCpuCulling(enabled);
    }

    bool Renderer::Impl::IsCpuCullingEnabled() const
    {
        return mIndirectDraw && mIndirectDraw->IsCpuCullingEnabled();
    }

    CpuCullStats Renderer::Impl::GetCpuCullStats() const
    {
        return mIndirectDraw ? mIndirectDraw->GetCpuCullStats()
                             : CpuCullStats {};
    }

    StaticInstancesHandle Renderer::Impl::CreateStaticInstances(
        const std::span<const SceneInstanceUpload> instances)
    {
        return mIndirectDraw ? mIndirectDraw->CreateStaticInstances(instances)
                             : StaticInstancesHandle {};
    }

    bool Renderer::Impl::UpdateStaticInstances(
        const StaticInstancesHandle                handle,
        const std::span<const SceneInstanceUpload> instances)
    {
        return mIndirectDraw &&
               mIndirectDraw->UpdateStaticInstances(handle, instances);
    }

    bool Renderer::Impl::SetStaticInstancesVisible(
        const StaticInstancesHandle handle, const bool visible)
    {
        return mIndirectDraw &&
               mIndirectDraw->SetStaticInstancesVisible(handle, visible);
    }

    bool Renderer::Impl::DestroyStaticInstances(
        const StaticInstancesHandle handle)
    {
        return mIndirectDraw && mIndirectDraw->DestroyStaticInstances(handle);
    }

    void Renderer::Impl::UploadBoneMatrices(const std::span<const Mat4> bones)
    {
        UploadBoneMatrices(0, bones);
    }

    void Renderer::Impl::UploadBoneMatrices(const std::uint32_t boneOffset,
                                            const std::span<const Mat4> bones)
    {
        BeginBoneMatrixUploads();
        ReserveBoneMatrixUploads(1, static_cast<std::uint32_t>(bones.size()));
        UploadBoneMatrixUploads(boneOffset, bones);
        EndBoneMatrixUploads();
    }

    void Renderer::Impl::BeginBoneMatrixUploads()
    {
        if (auto boneResources =
                mServiceProvider->GetService<BoneMatrixResources>())
        {
            boneResources->BeginBoneUploads();
        }
    }

    void Renderer::Impl::ReserveBoneMatrixUploads(
        const std::uint32_t uploadCount, const std::uint32_t totalMatrices)
    {
        if (auto boneResources =
                mServiceProvider->GetService<BoneMatrixResources>())
        {
            boneResources->ReserveBoneUploads(uploadCount, totalMatrices);
        }
    }

    void Renderer::Impl::UploadBoneMatrixUploads(
        const std::uint32_t boneOffset, const std::span<const Mat4> bones)
    {
        if (auto boneResources =
                mServiceProvider->GetService<BoneMatrixResources>())
        {
            boneResources->UploadBoneUploads(boneOffset, bones);
        }
    }

    void Renderer::Impl::EndBoneMatrixUploads()
    {
        if (auto boneResources =
                mServiceProvider->GetService<BoneMatrixResources>())
        {
            // Outside BeginFrame..Present, BeginFrame writes them.
            if (isRecordingFrame())
                boneResources->EndBoneUploads(
                    mSwapChain->GetCurrentFrameIndex());
            else
                boneResources->HoldBoneUploads();
            mBoneUploadsHeld = !isRecordingFrame();
        }
    }

    void Renderer::Impl::RebuildGpuAnimPass()
    {
        if (deferWhileRecording([this] { RebuildGpuAnimPass(); }))
            return;

        if (!mDevice || !mServiceProvider)
            return;
        const bool wasEnabled = mGpuAnimPass && mGpuAnimPass->IsEnabled();
        mDevice->WaitIdle();
        mGpuAnimPass.reset();
        mGpuAnimPass =
            mServiceProvider->GetService<GpuAnimPassBuilder>()->Build();
        if (mGpuAnimPass)
            mGpuAnimPass->SetEnabled(wasEnabled);
    }

    void Renderer::Impl::ReleaseWindowScope()
    {
        // Also runs while unwinding from an error: a lost device must not
        // throw a second time.
        try
        {
            mDevice->WaitIdle();
        }
        catch (const vk::DeviceLostError&)
        {
            mDevice->MarkLost();
        }
        if (mGpuAnimPass)
            mGpuAnimPass->ReleaseFrameLeases();
        // Scoped services holding their own provider keep the whole window
        // scope (renderer, swapchain, surface) alive after it is closed.
        mFrameStages.clear();
        mDeferredCalls.clear();
        mServiceProvider->GetService<IBLService>()->ReleaseServiceProvider();
        mServiceProvider = nullptr;
    }

    bool Renderer::Impl::ReadbackGpuAnimBones(const std::uint32_t   frameIndex,
                                              const std::uint32_t   boneOffset,
                                              const std::span<Mat4> out)
    {
        if (!mGpuAnimPass)
            return false;
        return mGpuAnimPass->ReadbackBones(
            mCommandPool, frameIndex, boneOffset,
            static_cast<std::uint32_t>(out.size()), out);
    }

    bool Renderer::Impl::DispatchGpuAnimImmediate(
        const std::span<const GpuAnimInstance> instances,
        const std::uint32_t                    frameIndex)
    {
        if (!mGpuAnimPass || instances.empty())
            return false;
        mGpuAnimPass->SetCopyPrevBones(false);
        mGpuAnimPass->UploadInstances(instances);
        mGpuAnimPass->SetEnabled(true);
        mGpuAnimPass->DispatchImmediate(mCommandPool, frameIndex);
        return true;
    }

    void Renderer::Impl::SetGpuAnimJointExtract(
        const std::span<const GpuJointExtractRequest> requests)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->SetJointExtractList(requests);
    }

    bool Renderer::Impl::PollGpuAnimJointExtract(
        const std::span<GpuJointExtractSample> out, std::uint32_t* outCount)
    {
        if (!mGpuAnimPass)
            return false;
        return mGpuAnimPass->PollJointExtract(out, outCount);
    }

    bool Renderer::Impl::PollGpuAnimTiming(GpuAnimTimingSample& out)
    {
        out = {};
        if (!mGpuAnimPass)
            return false;
        return mGpuAnimPass->PollTiming(out);
    }

    void Renderer::Impl::SetGpuAnimCopyPrevBones(const bool enabled)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->SetCopyPrevBones(enabled);
    }

    void Renderer::Impl::BeginGpuAnimInstanceUploads()
    {
        if (mGpuAnimPass)
            mGpuAnimPass->BeginInstanceUploads();
    }

    void Renderer::Impl::ReserveGpuAnimInstanceUploads(
        const std::uint32_t count)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->ReserveInstanceUploads(count);
    }

    void Renderer::Impl::UploadGpuAnimInstanceUploads(
        const std::span<const GpuAnimInstance> instances)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadInstanceUploads(instances);
    }

    void Renderer::Impl::EndGpuAnimInstanceUploads()
    {
        if (mGpuAnimPass)
            mGpuAnimPass->EndInstanceUploads();
    }

    void Renderer::Impl::UploadGpuAnimInstances(
        const std::span<const GpuAnimInstance> instances)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadInstances(instances);
    }

    void Renderer::Impl::CaptureGpuAnimDebugSnapshot(
        GpuAnimDebugSnapshot& out) const
    {
        if (mGpuAnimPass)
            mGpuAnimPass->CaptureDebugSnapshot(out);
    }

    std::uint32_t Renderer::Impl::FindGpuAnimClipSlot(
        const std::uint64_t key) const
    {
        if (!mGpuAnimPass)
            return 0xffffffffu;
        return mGpuAnimPass->FindClipSlot(key);
    }

    std::uint32_t Renderer::Impl::EnsureGpuAnimClipResident(
        const std::uint64_t key, const BakedClip& clip)
    {
        if (!mGpuAnimPass)
            return 0xffffffffu;
        return mGpuAnimPass->EnsureClipResident(key, clip);
    }

    std::uint32_t Renderer::Impl::GetGpuAnimResidentClipCount() const
    {
        if (!mGpuAnimPass)
            return 0;
        return mGpuAnimPass->ResidentClipCount();
    }

    std::uint32_t Renderer::Impl::GetGpuAnimJointsPerClipSlot() const
    {
        if (!mGpuAnimPass)
            return 0;
        return mGpuAnimPass->JointsPerClipSlot();
    }

    std::uint32_t Renderer::Impl::GetGpuAnimClipCapacity() const
    {
        if (!mGpuAnimPass)
            return 0;
        return mGpuAnimPass->ClipCapacity();
    }

    std::uint32_t Renderer::Impl::GetGpuAnimSkeletonCapacity() const
    {
        if (!mGpuAnimPass)
            return 0;
        return mGpuAnimPass->SkeletonCapacity();
    }

    std::uint32_t Renderer::Impl::GetGpuAnimBakeSampleCapacity() const
    {
        if (!mGpuAnimPass)
            return 0;
        return mGpuAnimPass->MaxBakedJoints();
    }

    void Renderer::Impl::RetireGpuAnimFrameSlot(
        const std::uint32_t frameIndex) const
    {
        if (mGpuAnimPass)
            mGpuAnimPass->RetireFrameSlot(frameIndex);
    }

    std::uint32_t Renderer::Impl::FindGpuAnimSkeletonSlot(
        const std::uint64_t key) const
    {
        if (!mGpuAnimPass)
            return 0xffffffffu;
        return mGpuAnimPass->FindSkeletonSlot(key);
    }

    std::uint32_t Renderer::Impl::EnsureGpuAnimSkeletonResident(
        const std::uint64_t key, const GpuSkeletonPack& skeleton,
        const std::uint32_t rootJoint)
    {
        if (!mGpuAnimPass)
            return 0xffffffffu;
        return mGpuAnimPass->EnsureSkeletonResident(key, skeleton, rootJoint);
    }

    std::uint32_t Renderer::Impl::GetGpuAnimResidentSkeletonCount() const
    {
        if (!mGpuAnimPass)
            return 0;
        return mGpuAnimPass->ResidentSkeletonCount();
    }

    void Renderer::Impl::PinGpuAnimSkeletonSlot(const std::uint32_t slot,
                                                const bool          pinned)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->PinSkeletonSlot(slot, pinned);
    }

    void Renderer::Impl::UploadGpuAnimSkeleton(const GpuSkeletonPack& skeleton)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadSkeleton(skeleton);
    }

    void Renderer::Impl::ResetGpuAnimClipCache()
    {
        if (mGpuAnimPass)
            mGpuAnimPass->ResetClipCache();
    }

    bool Renderer::Impl::UploadGpuAnimClipSlot(const std::uint32_t slot,
                                               const std::uint64_t key,
                                               const BakedClip&    clip)
    {
        if (!mGpuAnimPass)
            return false;
        return mGpuAnimPass->UploadClipSlot(slot, key, clip);
    }

    void Renderer::Impl::PinGpuAnimClipSlot(const std::uint32_t slot,
                                            const bool          pinned)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->PinClipSlot(slot, pinned);
    }

    void Renderer::Impl::UploadGpuAnimBoneMask(
        const std::span<const float> weights)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadBoneMask(weights);
    }

    void Renderer::Impl::UploadGpuAnimRestJoints(
        const std::span<const GpuFloatJoint> joints)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadRestJoints(joints);
    }

    void Renderer::Impl::UploadGpuAnimRestJoints(
        const std::span<const GpuQuantJoint> joints)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadRestJoints(joints);
    }

    void Renderer::Impl::UploadGpuAnimRestJoints(
        const std::uint32_t                  skeletonSlot,
        const std::span<const GpuFloatJoint> joints)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadRestJoints(skeletonSlot, joints);
    }

    void Renderer::Impl::UploadGpuAnimRestJoints(
        const std::uint32_t                  skeletonSlot,
        const std::span<const GpuQuantJoint> joints)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->UploadRestJoints(skeletonSlot, joints);
    }

    void Renderer::Impl::SetGpuAnimRigIndices(
        const std::uint32_t lookJoint, const std::uint32_t ikRoot,
        const std::uint32_t ikMid, const std::uint32_t ikTip,
        const std::uint32_t rootJoint, const Vec3 lookLocalForward,
        const float lookMaxYawRad, const float lookMaxPitchRad)
    {
        if (mGpuAnimPass)
            mGpuAnimPass->SetRigIndices(
                lookJoint, ikRoot, ikMid, ikTip, rootJoint, lookLocalForward,
                lookMaxYawRad, lookMaxPitchRad);
    }

    BufferBuilder Renderer::Impl::GetBufferBuilder() const
    {
        return BufferBuilder(mDevice);
    }

    RenderTargetBuilder Renderer::Impl::GetRenderTargetBuilder() const
    {
        return RenderTargetBuilder(mDevice, mSurface, mServiceProvider);
    }

    void Renderer::Impl::BindBuffer(const skr::Arc<Buffer>& buffer) const
    {
        buffer->Bind(mCommandPool);
    }

    void Renderer::Impl::prepareCullView()
    {
        const auto cameraPos = Vec3(Inverse(mCurrentProjection.view)[3]);
        // Output size, so LODs do not depend on the upscaler's render scale.
        mIndirectDraw->SetCullView(cameraPos, getOutputExtent());
        mIndirectDraw->SetMeshLodCull(
            mWindowOptions->meshLodPixelRef, mWindowOptions->meshLodStep);
    }

    void Renderer::Impl::DispatchCull(const Mat4& viewProj, const CullMode mode,
                                      const std::uint32_t techniqueFilter)
    {
        const CullRequest request { viewProj, mode, techniqueFilter };
        DispatchCullBatch(std::span(&request, 1));
    }

    void Renderer::Impl::DispatchCullBatch(
        const std::span<const CullRequest> requests)
    {
        if (!mIndirectDraw || requests.empty())
            return;

        prepareCullView();
        mIndirectDraw->DispatchCullBatch(
            requests,
            HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ));
    }

    void Renderer::Impl::ExecuteDrawCommands(
        const bool bindMaterials, const std::uint32_t techniqueFilter)
    {
        if (!mIndirectDraw)
            return;

        const auto culling =
            mDrawPipelineLayoutOverride ? DrawCulling::AsBound
                                        : DrawCulling::BackfaceByMaterial;
        mIndirectDraw->ExecuteDraws(
            bindMaterials, GetActivePipelineLayout(), techniqueFilter, culling);
    }

    void Renderer::Impl::ExecutePickDrawCommands()
    {
        if (!mIndirectDraw)
            return;

        mIndirectDraw->ExecuteDraws(false, {});
    }

    void Renderer::Impl::RequestPick(const std::uint32_t x,
                                     const std::uint32_t y)
    {
        mPickRequested = true;
        mPickX         = x;
        mPickY         = y;
    }

    bool Renderer::Impl::TryConsumePickResult(std::uint32_t& outEntityId)
    {
        if (!mPickAwaitingReadback || !mPickPass || !mPickSubmitted)
            return false;

        // Non-blocking: the result is ready once the frame that copied the
        // pixel has retired. If that flight slot was already reused,
        // BeginFrame waited on it; otherwise poll its fence instead of
        // idling the whole device.
        const auto slots =
            std::max<std::uint64_t>(1u, mSwapChain->GetFlightSlotCount());
        const bool retired = mFrameNumber >= mPickFrameNumber + slots ||
                             mSwapChain->IsFrameSlotComplete(mPickFrameSlot);
        if (!retired)
            return false;

        outEntityId           = mPickPass->ReadPixel();
        mPickAwaitingReadback = false;
        mPickSubmitted        = false;
        return true;
    }

    void Renderer::Impl::RequestCullFrameDump()
    {
        mCullDumpRequested = true;
    }

    bool Renderer::Impl::TryConsumeCullFrameDump(CullFrameSnapshot& out)
    {
        if (!mCullDumpReady)
            return false;

        out              = std::move(mCullDumpPending);
        mCullDumpPending = {};
        mCullDumpReady   = false;
        return true;
    }

    void Renderer::Impl::applyMeteredExposure(const std::uint32_t frameIndex)
    {
        if (!mLightService)
            return;
        std::optional<float> metered;
        if (mAutoExposurePass &&
            HasFlag(mWindowOptions->renderFlags, RenderFlags::AutoExposure))
        {
            metered = mAutoExposurePass->ReadExposure(frameIndex);
        }
        LightServiceGpu::SetMeteredExposure(
            *mLightService, frameIndex, metered);
    }

    void Renderer::Impl::ResetExposure()
    {
        if (mAutoExposurePass)
            mAutoExposurePass->ResetHistory();
    }

    void Renderer::Impl::BeginFrame()
    {
        if (isRecordingFrame())
            abandonFrame();
        mFrameDropped = false;
        // Index loop: a call may queue another.
        for (std::size_t i = 0; i < mDeferredCalls.size(); ++i)
        {
            const auto call = std::move(mDeferredCalls[i]);
            call();
        }
        mDeferredCalls.clear();

        ++mFrameNumber;
        // A pick recorded into a frame that was never presented is lost with
        // its command buffer: request it again.
        if (mPickAwaitingReadback && !mPickSubmitted)
        {
            mPickAwaitingReadback = false;
            mPickRequested        = true;
        }
        mSwapChain->WaitNextFrame();
        // This slot's previous frame has retired: free objects released
        // while it (or anything earlier) could still use them.
        mDevice->CollectRetired();
        // The same fence proves this slot's clip leases are no longer read.
        RetireGpuAnimFrameSlot(mSwapChain->GetCurrentFrameIndex());
        applyMeteredExposure(mSwapChain->GetCurrentFrameIndex());
        mDebugDraw.Clear();
        mBillboardDraw.Clear();
        mUiDraw.Clear();

        if (mResizeEvent.has_value())
        {
            const auto newW        = mResizeEvent->width;
            const auto newH        = mResizeEvent->height;
            mWindowOptions->width  = newW;
            mWindowOptions->height = newH;
            mResizeEvent.reset();

            // The event size was read when the event was pumped. It can be
            // stale by now, e.g. the window was resized again before this
            // frame began. The surface extent is the authoritative size, so
            // rebuild only when the swapchain disagrees with it.
            const auto surfaceExtent = mSurface->QueryExtent();
            if (surfaceExtent.width != 0 && surfaceExtent.height != 0)
            {
                mWindowOptions->width  = surfaceExtent.width;
                mWindowOptions->height = surfaceExtent.height;

                const auto cur =
                    mSwapChain ? mSwapChain->GetExtent() : vk::Extent2D {};
                if (cur.width != surfaceExtent.width ||
                    cur.height != surfaceExtent.height)
                    RebuildSwapChain();
            }
        }

        if (mSwapChainStale)
            RebuildSwapChain();

        auto swapChainFrame = mSwapChain->GetNextFrame();

        while (!swapChainFrame)
        {
            RebuildSwapChain();
            if (mSwapChainStale)
            {
                // Minimized or closing: nothing to draw into. Return so the
                // application can pump events; the frame is recorded as
                // usual and thrown away.
                mFrameDropped = true;
                break;
            }
            swapChainFrame = mSwapChain->GetNextFrame();
        }

        mCommandPool->SetCommandBufferIndex(mSwapChain->GetCurrentFrameIndex());
        // The indirect draw's per-frame buffers and descriptor sets follow
        // this slot, also in a frame that uploads no scene: a stale slot may
        // still be in flight. Cheap when the slot already has the scene.
        if (mIndirectDraw)
            mIndirectDraw->CommitSceneFrame(mSwapChain->GetCurrentFrameIndex());
        if (mBoneUploadsHeld)
        {
            mServiceProvider->GetService<BoneMatrixResources>()
                ->FlushBoneUploads(mSwapChain->GetCurrentFrameIndex());
            mBoneUploadsHeld = false;
        }
        if (mComputeHost)
            mComputeHost->Collect(mSwapChain->GetCurrentFrameIndex());
        if (mShaderPasses)
            mShaderPasses->CollectQueries(mSwapChain->GetCurrentFrameIndex());

        // Objects released while this command buffer records must outlive
        // its submission.
        mRecordingId = mDevice->BeginRecording();

        const auto commandBuffer = mCommandPool->GetCommandBuffer();
        commandBuffer.reset();

        constexpr auto beginInfo = vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit);

        commandBuffer.begin(beginInfo);
    }

    void Renderer::Impl::EndScene()
    {
        if (!isRecordingFrame() || mSceneRecorded || mFrameDropped)
            return;
        mSceneRecorded = true;

        // After UiContext::End — enable/disable OS IME for next PumpEvents.
        if (mSurface)
        {
            if (auto platform = mServiceProvider->GetService<IPlatform>())
            {
                const bool want = mUiContext.WantTextInput();
                if (want != mTextInputActive)
                {
                    if (want)
                        platform->StartTextInput(mSurface->NativeWindow());
                    else
                        platform->StopTextInput(mSurface->NativeWindow());
                    mTextInputActive = want;
                }
                if (want)
                    platform->SetTextInputArea(
                        mSurface->NativeWindow(), mUiContext.TextInputArea());

                SystemCursor cursor = SystemCursor::Arrow;
                switch (mUiContext.MouseCursor())
                {
                    case UiMouseCursor::Hand:
                        cursor = SystemCursor::Hand;
                        break;
                    case UiMouseCursor::Move:
                        cursor = SystemCursor::Move;
                        break;
                    case UiMouseCursor::NotAllowed:
                        cursor = SystemCursor::NotAllowed;
                        break;
                    case UiMouseCursor::IBeam:
                        cursor = SystemCursor::IBeam;
                        break;
                    case UiMouseCursor::HSize:
                        cursor = SystemCursor::HSize;
                        break;
                    case UiMouseCursor::VSize:
                        cursor = SystemCursor::VSize;
                        break;
                    case UiMouseCursor::Arrow:
                    default:
                        cursor = SystemCursor::Arrow;
                        break;
                }
                const auto uiCursor = mUiContext.MouseCursor();
                if (uiCursor != mSystemCursor)
                {
                    platform->SetSystemCursor(cursor);
                    mSystemCursor = uiCursor;
                }
            }
        }

        // Overlays (and any other UiContext sharing this queue) may draw
        // without the renderer's own context having begun a frame; scale by
        // resolution like Begin() would so they follow 4K / HiDPI too.
        mUiLogicalScale =
            mUiContext.HasBegun()
                ? mUiContext.Scale()
                : mUiContext.ScaleForExtent(
                      { mWindowOptions->width, mWindowOptions->height });
        // Frame time for the upscaler, measured between Render calls.
        const auto now = std::chrono::steady_clock::now();
        if (mHasLastFrameStart)
            mFrameTimeDeltaMs = std::clamp(
                std::chrono::duration<float, std::milli>(now - mLastFrameStart)
                    .count(),
                0.1f, 100.0f);
        mLastFrameStart    = now;
        mHasLastFrameStart = true;

        advanceWind(mFrameTimeDeltaMs * 0.001f);

        // The only per-frame write of the camera uniforms. BeginFrame waited
        // for this slot, while the other slots may still be read by the GPU:
        // changing them mid-frame would light a frame's depth with another
        // frame's camera.
        mPreparedProjection = prepareDeferredProjection(mCurrentProjection);
        mDeferredPass->UpdateProjection(
            mPreparedProjection, mSwapChain->GetCurrentFrameIndex());

        // The lights follow the same rule: UpdateCamera may run before
        // BeginFrame, when this slot's buffers are still being read.
        if (mLightService && mLightView)
            mLightService->Update(mSwapChain->GetCurrentFrameIndex(),
                                  mLightView->position, mLightView->forward);

        auto ctx                 = makeFrameContext();
        ctx.frameTimeDeltaMs     = mFrameTimeDeltaMs;
        ctx.resetUpscalerHistory = mResetUpscalerHistory;
        mResetUpscalerHistory    = false;
        ctx.velocityJitterDelta =
            velocityIncludesJitter() ? mPrevJitterPixels - mJitterPixels
                                     : Vec2 { 0.0f, 0.0f };
        const auto commandBuffer = mCommandPool->GetCommandBuffer();
        const auto frameIndex    = mSwapChain->GetCurrentFrameIndex();
        const auto frameCount    = mSwapChain->GetFrameCount();

        // Poll THIS FiF slot before reuse. BeginFrame's WaitNextFrame already
        // waited for this slot's prior GPU work — do not poll frameIndex-1
        // (still in flight) and do not use VK_QUERY_RESULT_WAIT (can
        // DEVICE_LOST).
        FrameGpuTimingSample sample = mLastFrameGpuTiming;
        if (mFrameTimestampPool && mFrameTimestampPeriodNs > 0.f &&
            frameIndex < mFrameTimingSlotPending.size() &&
            mFrameTimingSlotPending[frameIndex])
        {
            const auto base       = frameTimestampBase(frameIndex);
            const auto stageCount = std::min(
                mFrameTimingSlotStageCount[frameIndex], kMaxFrameGpuStages);
            if (stageCount > 0)
            {
                const auto queryCount = stageCount * kTimestampsPerStage;
                std::array<std::uint64_t,
                           kMaxFrameGpuStages * kTimestampsPerStage>
                           stamps {};
                const auto result = mDevice->Get().getQueryPoolResults(
                    mFrameTimestampPool, base, queryCount,
                    sizeof(std::uint64_t) * queryCount, stamps.data(),
                    sizeof(std::uint64_t), vk::QueryResultFlagBits::e64);
                if (result == vk::Result::eSuccess)
                {
                    sample            = {};
                    sample.enabled    = true;
                    sample.stageCount = stageCount;
                    float total       = 0.f;
                    for (std::uint32_t i = 0; i < stageCount; ++i)
                    {
                        const auto  a = stamps[i * 2];
                        const auto  b = stamps[i * 2 + 1];
                        const float ms =
                            (b > a) ? static_cast<float>(b - a) *
                                          mFrameTimestampPeriodNs * 1.0e-6f
                                    : 0.f;
                        sample.stages[i].gpuMs = ms;
                        total += ms;
                        if (i < mFrameStages.size())
                        {
                            const char* name = mFrameStages[i]->Name();
                            if (name)
                            {
                                std::strncpy(sample.stages[i].name, name,
                                             sizeof(sample.stages[i].name) - 1);
                            }
                        }
                    }
                    sample.totalGpuMs = total;
                }
            }
            mFrameTimingSlotPending[frameIndex] = 0;
        }
        mLastFrameGpuTiming = sample;

        if (mCullDumpRequested && mIndirectDraw)
        {
            mCullDumpPending = {};
            // Capture Hi-Z before stages rebuild it — this is what CullFrustum
            // samples this frame.
            CullHiZDump hiz {};
            if (mIndirectDraw->CaptureHiZ(hiz))
                mCullDumpPending.hiz = std::move(hiz);
        }

        // Before anything reads them: materials, mesh tables and the other
        // shared buffers changed while frames were in flight.
        mDevice->RecordPendingWrites(commandBuffer, mRecordingId);

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::Frame);

        const auto timedStages =
            std::min(static_cast<std::uint32_t>(mFrameStages.size()),
                     kMaxFrameGpuStages);
        if (mFrameTimestampPool && timedStages > 0)
        {
            const auto base = frameTimestampBase(frameIndex);
            commandBuffer.resetQueryPool(
                mFrameTimestampPool, base, timedStages * kTimestampsPerStage);
        }

        constexpr auto kTsStage = vk::PipelineStageFlagBits::eBottomOfPipe;

        const bool pickWasRequested = mPickRequested;

        if (mComputeHost)
            mComputeHost->Record(ComputeStage::BeforeRendering, commandBuffer,
                                 frameIndex);

        if (mShaderPasses)
        {
            updatePassFrame();
            mShaderPasses->RecordQueries(
                commandBuffer, frameIndex, mShaderPasses->frame);
        }

        for (std::uint32_t i = 0; i < mFrameStages.size(); ++i)
        {
            auto& stage = mFrameStages[i];
            mDevice->BeginDebugLabel(
                commandBuffer, DebugLabel::ForStage(stage->Name()));
            if (i < timedStages)
            {
                writeFrameTimestamp(
                    commandBuffer,
                    frameTimestampBase(frameIndex) + i * kTimestampsPerStage,
                    kTsStage);
            }
            stage->Execute(ctx);
            if (i < timedStages)
            {
                writeFrameTimestamp(commandBuffer,
                                    frameTimestampBase(frameIndex) +
                                        i * kTimestampsPerStage + 1,
                                    kTsStage);
            }
            mDevice->EndDebugLabel(commandBuffer);
        }
        mDevice->EndDebugLabel(commandBuffer);

        // The Pick stage recorded a new copy this frame: it is not readable
        // until this frame's submission retires.
        if (pickWasRequested && !mPickRequested)
            mPickSubmitted = false;

        if (mCullDumpRequested && mIndirectDraw)
        {
            auto hizPixels  = std::move(mCullDumpPending.hiz.pixels);
            auto hizReady   = mCullDumpPending.hiz.ready;
            auto hizPresent = mCullDumpPending.hiz.present;
            auto hizW       = mCullDumpPending.hiz.width;
            auto hizH       = mCullDumpPending.hiz.height;
            auto hizMips    = mCullDumpPending.hiz.mipCount;
            mIndirectDraw->CaptureCullInputs(mCullDumpPending);
            mCullDumpPending.hiz.pixels   = std::move(hizPixels);
            mCullDumpPending.hiz.present  = hizPresent;
            mCullDumpPending.hiz.ready    = hizReady;
            mCullDumpPending.hiz.width    = hizW;
            mCullDumpPending.hiz.height   = hizH;
            mCullDumpPending.hiz.mipCount = hizMips;
            mCullDumpPending.hiz.file     = "hiz.r32f";
            mCullDumpPending.hiz.enabled =
                mCullDumpPending.pushConstants.hizEnabled != CullFlags::None;
            mCullDumpRequested        = false;
            mCullDumpAwaitingReadback = true;
            mCullDumpFrameIndex       = mSwapChain->GetCurrentFrameIndex();
        }

        if (mFrameTimestampPool && timedStages > 0 &&
            frameIndex < mFrameTimingSlotPending.size())
        {
            mFrameTimingSlotPending[frameIndex]    = 1;
            mFrameTimingSlotStageCount[frameIndex] = timedStages;
        }

        (void) frameCount;
    }

    void Renderer::Impl::Present()
    {
        if (!isRecordingFrame())
            return;
        if (mFrameDropped)
        {
            mDevice->AbandonRecording(mRecordingId);
            mRecordingId = 0;
            mUIPassOpen  = false;
            return;
        }

        if (mUIPassOpen)
        {
            mCompositePass->End(mCommandPool);
            mUIPassOpen = false;
        }

        auto commandBuffer = mCommandPool->GetCommandBuffer();
        if (mComputeHost)
            mComputeHost->Record(ComputeStage::AfterRendering, commandBuffer,
                                 mSwapChain->GetCurrentFrameIndex());
        recordViewportCapture(commandBuffer);
        recordFrameCapture(commandBuffer);
        commandBuffer.end();

        std::vector<vk::CommandBuffer> commandBuffers = { commandBuffer };

        const auto submittedSlot = mSwapChain->GetCurrentFrameIndex();
        auto       presentResult = mSwapChain->Present(commandBuffers);
        if (mComputeHost)
            mComputeHost->Submitted(submittedSlot);
        if (mShaderPasses)
            mShaderPasses->Submitted(submittedSlot);
        mDevice->EndRecording(mRecordingId);
        mRecordingId   = 0;
        mSceneRecorded = false;

        if (mPickAwaitingReadback && !mPickSubmitted)
        {
            mPickSubmitted   = true;
            mPickFrameSlot   = submittedSlot;
            mPickFrameNumber = mFrameNumber;
        }

        writeFrameCapture();

        if (presentResult == vk::Result::eErrorOutOfDateKHR ||
            presentResult == vk::Result::eSuboptimalKHR)
        {
            RebuildSwapChain();
        }
        else if (presentResult != vk::Result::eSuccess)
        {
            throw std::runtime_error("failed to present swap chain image!");
        }

        // Read cull outputs before the next frame's UploadSceneInstances
        // zeroes the FiF drawCount buffer.
        if (mCullDumpAwaitingReadback && mIndirectDraw)
        {
            std::uint32_t             drawCount = 0;
            std::vector<CullSurvivor> survivors;
            // Aggregate technique lists + main: Translucent overwrites main
            // with translucent-only draws, so reading All alone often yields 0.
            if (mIndirectDraw->ReadbackCullOutputsAggregated(
                    mCullDumpFrameIndex, drawCount, survivors))
            {
                mCullDumpPending.observedDrawCount = drawCount;
                mCullDumpPending.survivors         = std::move(survivors);
                mCullDumpPending.expected          = {};
                mCullDumpPending.expected.drawCount =
                    static_cast<int>(mCullDumpPending.observedDrawCount);
                mCullDumpPending.expected.mustSurviveEntityIds.reserve(
                    mCullDumpPending.survivors.size());
                for (const auto& s : mCullDumpPending.survivors)
                    mCullDumpPending.expected.mustSurviveEntityIds.push_back(
                        s.entityId);
                mCullDumpReady = true;
            }
            mCullDumpAwaitingReadback = false;
        }
    }

    bool Renderer::Impl::RequestViewportCapture()
    {
        if (!mOutputTarget)
            return false;
        if (!mViewportCaptureBuffer)
            mViewportCaptureRequested = true;
        return true;
    }

    void Renderer::Impl::recordViewportCapture(
        const vk::CommandBuffer commandBuffer)
    {
        if (!mViewportCaptureRequested || !mOutputTarget)
            return;
        mViewportCaptureRequested   = false;
        mViewportCaptureExtent      = mOutputTarget->GetExtent();
        mViewportCaptureFormat      = mOutputTarget->GetFormat();
        mViewportCaptureSlot        = mSwapChain->GetCurrentFrameIndex();
        mViewportCaptureFrameNumber = mFrameNumber;
        mViewportCaptureBuffer =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Readback)
                .SetSize(vk::DeviceSize { mViewportCaptureExtent.width } *
                         mViewportCaptureExtent.height * 4)
                .Build();

        // The composite (and the UI drawn over it) left the target ready for
        // sampling; the swapchain UI pass may have sampled it since.
        const auto image = mOutputTarget->GetColorImage()->GetImage();
        const auto range = vk::ImageSubresourceRange(
            vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
        const auto toCopy =
            vk::ImageMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(image)
                .setSubresourceRange(range);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eColorAttachmentOutput |
                vk::PipelineStageFlagBits::eFragmentShader,
            vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, toCopy);

        const auto region =
            vk::BufferImageCopy()
                .setImageSubresource(vk::ImageSubresourceLayers(
                    vk::ImageAspectFlagBits::eColor, 0, 0, 1))
                .setImageExtent(vk::Extent3D(mViewportCaptureExtent.width,
                                             mViewportCaptureExtent.height, 1));
        commandBuffer.copyImageToBuffer(
            image, vk::ImageLayout::eTransferSrcOptimal,
            mViewportCaptureBuffer->Get(), region);

        const auto toSample =
            vk::ImageMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(image)
                .setSubresourceRange(range);
        // Color output too: the next frame clears the target again.
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eFragmentShader |
                vk::PipelineStageFlagBits::eColorAttachmentOutput,
            {}, {}, {}, toSample);

        const auto toHost =
            vk::BufferMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eHostRead)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setBuffer(mViewportCaptureBuffer->Get())
                .setSize(vk::WholeSize);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eHost, {}, {}, toHost, {});
    }

    bool Renderer::Impl::TryConsumeViewportCapture(ViewportCapture& out)
    {
        if (!mViewportCaptureBuffer)
            return false;

        // Same retirement rule as TryConsumePickResult.
        const auto slots =
            std::max<std::uint64_t>(1u, mSwapChain->GetFlightSlotCount());
        if (mFrameNumber < mViewportCaptureFrameNumber + slots &&
            !mSwapChain->IsFrameSlotComplete(mViewportCaptureSlot))
            return false;

        const auto buffer = std::exchange(mViewportCaptureBuffer, nullptr);
        buffer->InvalidateForHostRead();
        const auto* pixels =
            static_cast<const std::uint8_t*>(buffer->GetMapped());
        if (!pixels)
            return false;

        const bool bgra = mViewportCaptureFormat == vk::Format::eB8G8R8A8Srgb ||
                          mViewportCaptureFormat == vk::Format::eB8G8R8A8Unorm;
        out.width       = mViewportCaptureExtent.width;
        out.height      = mViewportCaptureExtent.height;
        out.rgba.resize(std::size_t { out.width } * out.height * 4u);
        for (std::size_t i = 0; i < out.rgba.size(); i += 4)
        {
            out.rgba[i + 0] = pixels[i + (bgra ? 2 : 0)];
            out.rgba[i + 1] = pixels[i + 1];
            out.rgba[i + 2] = pixels[i + (bgra ? 0 : 2)];
            out.rgba[i + 3] = 255;
        }
        return true;
    }

    void Renderer::Impl::recordFrameCapture(
        const vk::CommandBuffer commandBuffer)
    {
        static const char* path = std::getenv("FREYA_CAPTURE_PATH");
        if (!path || !mSwapChain)
            return;
        static const std::uint64_t frame = [] {
            const char* value = std::getenv("FREYA_CAPTURE_FRAME");
            return value ? std::strtoull(value, nullptr, 10) : 240ull;
        }();
        if (mFrameNumber != frame)
            return;

        const auto& frames = mSwapChain->GetFrames();
        const auto  index  = mSwapChain->GetCurrentImageIndex();
        if (index >= frames.size())
            return;
        const auto image = frames[index].image;
        mCaptureExtent   = mSwapChain->GetExtent();
        mCaptureBuffer =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Readback)
                .SetSize(vk::DeviceSize { mCaptureExtent.width } *
                         mCaptureExtent.height * 4)
                .Build();

        const auto range = vk::ImageSubresourceRange(
            vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
        const auto toCopy =
            vk::ImageMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setOldLayout(vk::ImageLayout::ePresentSrcKHR)
                .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setImage(image)
                .setSubresourceRange(range);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eColorAttachmentOutput,
            vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, toCopy);
        const auto region =
            vk::BufferImageCopy()
                .setImageSubresource(vk::ImageSubresourceLayers(
                    vk::ImageAspectFlagBits::eColor, 0, 0, 1))
                .setImageExtent(vk::Extent3D(
                    mCaptureExtent.width, mCaptureExtent.height, 1));
        commandBuffer.copyImageToBuffer(
            image, vk::ImageLayout::eTransferSrcOptimal, mCaptureBuffer->Get(),
            region);
        const auto toPresent =
            vk::ImageMemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
                .setDstAccessMask({})
                .setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setNewLayout(vk::ImageLayout::ePresentSrcKHR)
                .setImage(image)
                .setSubresourceRange(range);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eBottomOfPipe, {}, {}, {}, toPresent);
        mCapturePending = true;
    }

    void Renderer::Impl::writeFrameCapture()
    {
        if (!mCapturePending || !mCaptureBuffer)
            return;
        mCapturePending = false;
        mDevice->WaitIdle();
        mCaptureBuffer->InvalidateForHostRead();

        const auto* pixels =
            static_cast<const std::uint8_t*>(mCaptureBuffer->GetMapped());
        const char* path = std::getenv("FREYA_CAPTURE_PATH");
        if (!pixels || !path)
            return;
        const auto format = mSurface->QuerySurfaceFormat().format;
        const bool bgra   = format == vk::Format::eB8G8R8A8Srgb ||
                            format == vk::Format::eB8G8R8A8Unorm;

        std::FILE* file = std::fopen(path, "wb");
        if (!file)
            return;
        std::fprintf(file, "P6\n%u %u\n255\n", mCaptureExtent.width,
                     mCaptureExtent.height);
        std::vector<std::uint8_t> row(mCaptureExtent.width * 3u);
        for (std::uint32_t y = 0; y < mCaptureExtent.height; ++y)
        {
            const auto* src =
                pixels + std::size_t { y } * mCaptureExtent.width * 4u;
            for (std::uint32_t x = 0; x < mCaptureExtent.width; ++x)
            {
                row[x * 3 + 0] = src[x * 4 + (bgra ? 2 : 0)];
                row[x * 3 + 1] = src[x * 4 + 1];
                row[x * 3 + 2] = src[x * 4 + (bgra ? 0 : 2)];
            }
            std::fwrite(row.data(), 1, row.size(), file);
        }
        std::fclose(file);
        mCaptureBuffer.reset();
    }

    void Renderer::Impl::EndFrame()
    {
        EndScene();
        Present();
    }

    void Renderer::Impl::NextSubpass()
    {
        mDeferredPass->NextSubpass(mCommandPool);
    }

    void Renderer::Impl::BindSubpass(const std::uint32_t subpass)
    {
        mDeferredPass->BindPipeline(
            subpass, mCommandPool, mSwapChain->GetCurrentFrameIndex());
    }

    void Renderer::Impl::AdvanceSubpass(const std::uint32_t subpass)
    {
        mDeferredPass->AdvanceSubpass(
            subpass, mCommandPool, mSwapChain->GetCurrentFrameIndex());
    }

} // namespace FREYA_NAMESPACE
