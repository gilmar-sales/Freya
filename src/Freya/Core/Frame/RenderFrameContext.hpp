#pragma once

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Core/Billboard/BillboardPass.hpp"
#include "Freya/Core/Gpu/GpuAnimPass.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Passes/AutoExposurePass.hpp"
#include "Freya/Core/Passes/BloomPass.hpp"
#include "Freya/Core/Passes/CompositePass.hpp"
#include "Freya/Core/Passes/DebugDrawPass.hpp"
#include "Freya/Core/Passes/DeferredCompressedPass.hpp"
#include "Freya/Core/Passes/MotionBlurPass.hpp"
#include "Freya/Core/Passes/PickPass.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Passes/SsaoPass.hpp"
#include "Freya/Core/Passes/SsrPass.hpp"
#include "Freya/Core/Passes/TranslucentPass.hpp"
#include "Freya/Core/Passes/VolumetricPass.hpp"
#include "Freya/Core/StageContext.hpp"
#include "Freya/Core/Ui/UiPass.hpp"
#include "Freya/Core/Upscale/IUpscaler.hpp"
#include "Freya/Core/Upscale/SharpenPass.hpp"
#include "Freya/Core/Upscale/VelocityDilatePass.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"
#include "Freya/Internal/VulkanCompat.hpp"
#include "Freya/WindowOptions.hpp"

#include <functional>
#include <span>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    class Image;
    class ComputeHost;
    class ShaderPassHost;
    class RenderTarget;

    /**
     * @brief Internal stage context: public StageContext plus pass pointers.
     *
     * Pointers alias Renderer-owned Arcs; stages must not outlive the
     * Renderer::EndScene / Rebuild call that created the context.
     */
    struct RenderFrameContext : StageContext
    {
        [[nodiscard]] vk::Extent2D VkExtent() const
        {
            return ToVkExtent(renderExtent);
        }

        /// True when the scene renders below the output resolution (an
        /// upscaler is active). Scene-sized and output-sized attachments then
        /// cannot share a framebuffer.
        [[nodiscard]] bool IsScaled() const
        {
            return renderExtent.width != outputExtent.width ||
                   renderExtent.height != outputExtent.height;
        }

        skr::Arc<CommandPool> commandPool;
        skr::Arc<SwapChain>   swapChain;

        ProjectionUniformBuffer* projection = nullptr;

        skr::Arc<DeferredCompressedPass>* deferred     = nullptr;
        skr::Arc<SsaoPass>*               ssaoPass     = nullptr;
        skr::Arc<TranslucentPass>*        translucent  = nullptr;
        skr::Arc<AutoExposurePass>*       autoExposure = nullptr;
        /// Froxel volumetric fog; always built, runs only while enabled.
        skr::Arc<VolumetricPass>* volumetric = nullptr;
        /// Screen-space reflections; always built, runs only while enabled.
        skr::Arc<SsrPass>*        ssr        = nullptr;
        skr::Arc<BloomPass>*      bloom      = nullptr;
        skr::Arc<CompositePass>*  composite  = nullptr;
        skr::Arc<MotionBlurPass>* motionBlur = nullptr;
        skr::Arc<IUpscaler>*      upscaler   = nullptr;
        /// Sharpens the upscaler output; null when no upscaler is active.
        skr::Arc<SharpenPass>* sharpen = nullptr;
        /// Foremost-surface velocity for the upscaler; null without upscaler.
        skr::Arc<VelocityDilatePass>* velocityDilate = nullptr;
        /// Real time since the previous frame, for the upscaler.
        float frameTimeDeltaMs = 16.7f;
        /// The camera jumped this frame: drop the upscaler's history.
        bool resetUpscalerHistory = false;
        /// Jitter carried by this frame's velocity (previous - current, in
        /// render pixels); zero when the velocity has no jitter.
        Vec2 velocityJitterDelta { 0.0f, 0.0f };
        /// Sub-pixel jitter of this frame, in render pixels.
        const Vec2*             jitterPixels       = nullptr;
        skr::Arc<ShadowPass>*   shadow             = nullptr;
        skr::Arc<PickPass>*     pick               = nullptr;
        skr::Arc<LightService>* lights             = nullptr;
        skr::Arc<Image>*        bloomFallbackImage = nullptr;
        skr::Arc<Image>*        ssaoFallbackImage  = nullptr;
        vk::Sampler*            compositeSampler   = nullptr;
        skr::Arc<RenderTarget>* outputTarget       = nullptr;

        ComputeHost*             compute        = nullptr;
        ShaderPassHost*          shaderPasses   = nullptr;
        skr::Arc<DebugDrawPass>* debugDrawPass  = nullptr;
        skr::Arc<BillboardPass>* billboardPass  = nullptr;
        BillboardDraw*           billboardDraw  = nullptr;
        skr::Arc<UiPass>*        uiPass         = nullptr;
        UiDraw*                  uiDraw         = nullptr;
        float*                   uiLogicalScale = nullptr;
        skr::Arc<GpuAnimPass>*   gpuAnim        = nullptr;
        IndirectDrawSystem*      indirectDraw   = nullptr;

        bool*          pickRequested        = nullptr;
        std::uint32_t* pickX                = nullptr;
        std::uint32_t* pickY                = nullptr;
        bool*          pickAwaitingReadback = nullptr;

        vk::PipelineLayout* drawPipelineLayoutOverride = nullptr;
        std::uint32_t*      usedTechniqueMask          = nullptr;

        // Internal-only callbacks (public DispatchCull / ExecuteDraws are on
        // StageContext and alias these during makeFrameContext).
        std::function<void()> executePickDraws;
        /// Several culls behind one barrier pair (see DispatchCullBatch).
        std::function<void(std::span<const CullRequest>)> dispatchCullBatch;
        std::function<void()>                             buildHiZ;
        std::function<void()>                             drawImpostors;
        std::function<void(std::uint32_t, const skr::Arc<Image>&, bool)>
                                          beginComposite;
        std::function<void()>             commitPrevViewProjection;
        std::function<void(vk::Extent2D)> resizePickPass;
        std::function<skr::Arc<Image>()>  createSsaoFallback;
        std::function<void()>             drawDebugOverlay;
        std::function<void()>             recordModelPreviews;
    };

    inline RenderFrameContext& AsRenderFrameContext(StageContext& ctx)
    {
        return static_cast<RenderFrameContext&>(ctx);
    }

    inline const RenderFrameContext& AsRenderFrameContext(
        const StageContext& ctx)
    {
        return static_cast<const RenderFrameContext&>(ctx);
    }

} // namespace FREYA_NAMESPACE
