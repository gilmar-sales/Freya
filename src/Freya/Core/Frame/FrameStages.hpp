#pragma once

#include "Freya/Compute/ComputeTypes.hpp"
#include "Freya/Core/IFrameStage.hpp"
#include "Freya/Core/ShaderPass.hpp"

namespace FREYA_NAMESPACE
{
    class PickFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Pick"; }
        void                      Execute(StageContext& ctx) override;
    };

    class DeferredGeometryFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "DeferredGeometry";
        }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class SsaoFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Ssao"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /// Build the light tiles once for VSM and lighting (also with shadows off).
    class LightCullFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "LightCull"; }
        void                      Execute(StageContext& ctx) override;
    };

    class VirtualShadowFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "VirtualShadow";
        }
        void Execute(StageContext& ctx) override;
    };

    class LightingFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Lighting"; }
        void                      Execute(StageContext& ctx) override;
    };

    class MotionBlurFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "MotionBlur"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class TranslucentFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "Translucent";
        }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class BillboardVfxFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "BillboardVfx";
        }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class BillboardUiFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "BillboardUi";
        }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /// Temporal upscale of the scene colour. Runs after the transparent and
    /// billboard passes, before bloom and composite. Does nothing while no
    /// upscaler backend is active.
    class UpscaleFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Upscale"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /**
     * @brief Auto exposure: luminance histogram and adaptation of the scene
     * colour. Runs after Upscale (output-resolution scene) and before Bloom.
     * The multiplier it produces is applied by the composite. Does nothing
     * unless RenderFlags::AutoExposure is set.
     */
    class AutoExposureFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "AutoExposure";
        }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /// Froxel volumetric fog. Runs after the virtual shadow maps (it samples
    /// them) and before the lighting pass, which reads the volume.
    class VolumetricFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Volumetric"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /// Screen-space reflections. Runs right after the lighting pass, which
    /// leaves the lit scene that the trace reads, and before motion blur and
    /// the translucent pass.
    class SsrFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Ssr"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class BloomFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Bloom"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class CompositeFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "Composite"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    class ScreenUiFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "ScreenUi"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /**
     * @brief Records registered UiModelPreview stacks before ScreenUi.
     */
    class ModelPreviewFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override
        {
            return "ModelPreview";
        }
        void Execute(StageContext& ctx) override;
    };

    class DebugDrawFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "DebugDraw"; }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;
    };

    /**
     * @brief GPU animation compute (fills bone SSBO). Runs before Pick.
     *
     * No-op while GpuAnimPass is disabled or instanceCount == 0 (CPU upload
     * path unchanged).
     */
    class GpuAnimFrameStage : public IFrameStage
    {
      public:
        [[nodiscard]] const char* Name() const override { return "GpuAnim"; }
        void                      Execute(StageContext& ctx) override;
    };

    /// Records the application's compute work of one ComputeStage.
    class ComputeFrameStage final : public IFrameStage
    {
      public:
        explicit ComputeFrameStage(const ComputeStage stage) : mStage(stage) {}

        [[nodiscard]] const char* Name() const override;
        void                      Execute(StageContext& ctx) override;

      private:
        ComputeStage mStage;
    };

    /// Runs the application's ShaderPasses of one PassStage.
    class ShaderPassFrameStage final : public IFrameStage
    {
      public:
        explicit ShaderPassFrameStage(const PassStage stage) : mStage(stage) {}

        [[nodiscard]] const char* Name() const override
        {
            return mStage == PassStage::AfterLighting ? "SurfacePasses"
                                                      : "ScenePasses";
        }
        void Rebuild(StageContext& ctx, skr::ServiceProvider& sp) override;
        void Execute(StageContext& ctx) override;

      private:
        PassStage mStage;
    };

} // namespace FREYA_NAMESPACE
