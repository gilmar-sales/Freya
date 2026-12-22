#include "Freya/WindowOptions.hpp"

#include <algorithm>
#include <cmath>

namespace FREYA_NAMESPACE
{

    bool IsDeferredDebugActive(DeferredDebugView view)
    {
        return view != DeferredDebugView::None;
    }

    bool DebugViewNeedsShadowData(DeferredDebugView view)
    {
        return view == DeferredDebugView::None ||
               view == DeferredDebugView::SsrRaw ||
               view == DeferredDebugView::Shadows;
    }

    bool DebugViewNeedsSsao(DeferredDebugView view)
    {
        return view == DeferredDebugView::None ||
               view == DeferredDebugView::SsrRaw ||
               view == DeferredDebugView::SsaoBlurred ||
               view == DeferredDebugView::SsaoRaw;
    }

    Extent2D ScaledExtent(Extent2D full, std::uint32_t divisor)
    {
        divisor = std::max(1u, divisor);
        return Extent2D { std::max(1u, full.width / divisor),
                          std::max(1u, full.height / divisor) };
    }

    namespace
    {
        VsmSettings ValidateVsm(VsmSettings s)
        {
            s.physicalPages = std::clamp(s.physicalPages, 64u, 4096u) / 64 * 64;
            s.maxLocalViews = std::min(s.maxLocalViews, 64u);
            const auto scale = [](float value, float fallback) {
                return std::isfinite(value) && value > 0.f
                           ? std::clamp(value, .05f, 64.f)
                           : fallback;
            };
            s.resolutionScale = scale(s.resolutionScale, 1.f);
            s.localTexelScale = scale(s.localTexelScale, 2.f);
            if (s.filter > VsmFilter::Pcf4x4)
                s.filter = VsmFilter::Pcf4x4;
            return s;
        }
    } // namespace

    VsmSettings GetVsmSettings(const WindowOptions& options)
    {
        return ValidateVsm(
            { options.vsmPhysicalPages, options.vsmResolutionScale,
              options.vsmLocalTexelScale, options.vsmMaxLocalViews,
              options.vsmFilter });
    }

    void ApplyVsmSettings(WindowOptions& options, VsmSettings settings)
    {
        const auto s               = ValidateVsm(settings);
        options.vsmPhysicalPages   = s.physicalPages;
        options.vsmResolutionScale = s.resolutionScale;
        options.vsmLocalTexelScale = s.localTexelScale;
        options.vsmMaxLocalViews   = s.maxLocalViews;
        options.vsmFilter          = s.filter;
    }

    void ApplyShadowQuality(WindowOptions& options, ShadowQuality quality)
    {
        if (quality != ShadowQuality::Off)
        {
            options.shadowQuality = quality;
            ApplyVsmSettings(options, ShadowSettingsFor(quality));
        }
        SetFlag(options.renderFlags, RenderFlags::Shadows,
                quality != ShadowQuality::Off);
    }

    void ApplySsaoQuality(WindowOptions& options, SsaoQuality quality)
    {
        if (quality == SsaoQuality::Off)
        {
            SetFlag(options.renderFlags, RenderFlags::Ssao, false);
            return;
        }

        SetFlag(options.renderFlags, RenderFlags::Ssao, true);
        switch (quality)
        {
            case SsaoQuality::Low:
                // Half-res (quarter-res reads as blocky after upsample).
                options.ssaoResolutionDivisor = 2;
                options.ssaoRadius            = 0.4f;
                options.ssaoBias              = 0.03f;
                options.ssaoPower             = 1.4f;
                options.ssaoIntensity         = 0.5f;
                break;
            case SsaoQuality::Medium:
                options.ssaoResolutionDivisor = 2;
                options.ssaoRadius            = 0.5f;
                options.ssaoBias              = 0.025f;
                options.ssaoPower             = 1.5f;
                options.ssaoIntensity         = 0.5f;
                break;
            case SsaoQuality::High:
                options.ssaoResolutionDivisor = 2;
                options.ssaoRadius            = 0.65f;
                options.ssaoBias              = 0.025f;
                options.ssaoPower             = 1.6f;
                options.ssaoIntensity         = 0.5f;
                break;
            case SsaoQuality::Ultra:
                options.ssaoResolutionDivisor = 1;
                options.ssaoRadius            = 0.8f;
                options.ssaoBias              = 0.02f;
                options.ssaoPower             = 1.7f;
                options.ssaoIntensity         = 0.5f;
                break;
            case SsaoQuality::Off:
                break;
        }
    }

    void ApplyBloomQuality(WindowOptions& options, BloomQuality quality)
    {
        if (quality == BloomQuality::Off)
        {
            SetFlag(options.renderFlags, RenderFlags::Bloom, false);
            return;
        }

        SetFlag(options.renderFlags, RenderFlags::Bloom, true);
        options.bloomQuality = quality;
        options.bloomResolutionDivisor =
            quality == BloomQuality::Low     ? 4u
            : quality == BloomQuality::Ultra ? 1u
                                             : 2u;
    }

    void ApplyAnimationQuality(WindowOptions& options, AnimationQuality quality)
    {
        auto setBands = [&](const float e0, const float n0, const float e1,
                            const float n1, const float e2, const float n2) {
            options.animLodExitDist[0]  = e0;
            options.animLodEnterDist[0] = n0;
            options.animLodExitDist[1]  = e1;
            options.animLodEnterDist[1] = n1;
            options.animLodExitDist[2]  = e2;
            options.animLodEnterDist[2] = n2;
        };
        auto setHz = [&](const float h0, const float h1, const float h2,
                         const float h3) {
            options.animLodHz[0] = std::max(1.f, h0);
            options.animLodHz[1] = std::max(1.f, h1);
            options.animLodHz[2] = std::max(1.f, h2);
            options.animLodHz[3] = std::max(1.f, h3);
        };

        switch (quality)
        {
            case AnimationQuality::Off:
            case AnimationQuality::Ultra:
                SetFlag(options.animFlags, AnimFlags::Lod, false);
                setHz(1000.f, 1000.f, 1000.f, 1000.f);
                setBands(1e6f, 1e6f, 1e6f, 1e6f, 1e6f, 1e6f);
                options.animBakeHz = 30.f;
                break;
            case AnimationQuality::Low:
                SetFlag(options.animFlags, AnimFlags::Lod, true);
                setHz(30.f, 15.f, 8.f, 4.f);
                setBands(8.f, 6.f, 18.f, 14.f, 32.f, 26.f);
                options.animBakeHz = 20.f;
                break;
            case AnimationQuality::Medium:
                SetFlag(options.animFlags, AnimFlags::Lod, true);
                setHz(45.f, 22.f, 12.f, 6.f);
                setBands(12.f, 10.f, 24.f, 20.f, 42.f, 36.f);
                options.animBakeHz = 30.f;
                break;
            case AnimationQuality::High:
                SetFlag(options.animFlags, AnimFlags::Lod, true);
                setHz(60.f, 30.f, 15.f, 8.f);
                setBands(20.f, 17.f, 38.f, 32.f, 55.f, 48.f);
                options.animBakeHz = 30.f;
                break;
        }
    }

    [[nodiscard]] float AnimLodHz(const WindowOptions& o,
                                  const std::uint8_t   tier)
    {
        if (!HasFlag(o.animFlags, AnimFlags::Lod))
            return 1e6f;
        const auto i = std::min<std::uint8_t>(tier, 3u);
        return std::max(1.f, o.animLodHz[i]);
    }

    [[nodiscard]] float AnimLodMinHz(const WindowOptions& o)
    {
        if (!HasFlag(o.animFlags, AnimFlags::Lod))
            return 1e6f;
        return std::min(std::min(std::max(1.f, o.animLodHz[0]),
                                 std::max(1.f, o.animLodHz[1])),
                        std::min(std::max(1.f, o.animLodHz[2]),
                                 std::max(1.f, o.animLodHz[3])));
    }

    /**
     * @brief Advance a per-actor LOD accumulator; true when a pose update
     * is due this display frame. Rate is wall-clock Hz (capped by FPS).
     */
    bool ConsumeAnimLodTick(float& accum, float dt, float hz)
    {
        if (hz >= 1e5f)
        {
            accum = 0.f;
            return true;
        }
        const float interval = 1.f / std::max(hz, 1.f);
        accum += dt;
        if (accum < interval)
            return false;
        accum -= interval;
        if (accum >= interval)
            accum = std::fmod(accum, interval);
        return true;
    }

    /**
     * @brief Hysteresis tier update (0 Near … 3 Far) from camera distance.
     */
    void UpdateAnimLodTier(const WindowOptions& o, std::uint8_t& tier,
                           float dist)
    {
        if (!HasFlag(o.animFlags, AnimFlags::Lod))
        {
            tier = 0;
            return;
        }

        switch (tier)
        {
            case 0:
                if (dist > o.animLodExitDist[0])
                    tier = 1;
                break;
            case 1:
                if (dist < o.animLodEnterDist[0])
                    tier = 0;
                else if (dist > o.animLodExitDist[1])
                    tier = 2;
                break;
            case 2:
                if (dist < o.animLodEnterDist[1])
                    tier = 1;
                else if (dist > o.animLodExitDist[2])
                    tier = 3;
                break;
            default:
                if (dist < o.animLodEnterDist[2])
                    tier = 2;
                break;
        }
    }

} // namespace FREYA_NAMESPACE