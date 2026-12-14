#include "Freya/Core/Upscale/UpscalerFactory.hpp"

#include "Freya/Config.hpp"
#include "Freya/Core/Upscale/Fsr3Upscaler.hpp"

#if FREYA_HAS_XESS
    #include "Freya/Core/Upscale/XessRuntime.hpp"
    #include "Freya/Core/Upscale/XessUpscaler.hpp"
#endif

namespace FREYA_NAMESPACE
{
    skr::Arc<IUpscaler> CreateUpscaler(const UpscalerKind      kind,
                                       const skr::Arc<Device>& device,
                                       skr::ServiceProvider&   serviceProvider,
                                       const bool              reverseZ,
                                       const std::uint32_t     frameCount,
                                       const UpscalerQuality   quality)
    {
        switch (kind)
        {
            case UpscalerKind::None:
                return {};
            case UpscalerKind::Fsr3:
#if defined(_WIN32)
                if (!Fsr3Upscaler::IsRuntimeAvailable())
                    return {};
                return skr::MakeArc<Fsr3Upscaler>(
                    device,
                    serviceProvider,
                    reverseZ,
                    frameCount);
#else
                return {};
#endif
            case UpscalerKind::Xess:
#if FREYA_HAS_XESS
                if (!XessRuntime::Available())
                    return {};
                return skr::MakeArc<XessUpscaler>(
                    device,
                    serviceProvider,
                    reverseZ,
                    frameCount,
                    quality);
#else
                return {};
#endif
        }
        return {};
    }

    bool UpscalerAvailable(const UpscalerKind kind)
    {
        switch (kind)
        {
            case UpscalerKind::None:
                return false;
            case UpscalerKind::Fsr3:
#if defined(_WIN32)
                return Fsr3Upscaler::IsRuntimeAvailable();
#else
                return false;
#endif
            case UpscalerKind::Xess:
#if FREYA_HAS_XESS
                return XessRuntime::Available();
#else
                return false;
#endif
        }
        return false;
    }

    float UpscalerRenderScale(const UpscalerKind    kind,
                              const UpscalerQuality quality)
    {
        if (kind == UpscalerKind::Xess)
        {
            // XeSS 1.3+ presets (the SDK's xess_sr_developer_guide table).
            switch (quality)
            {
                case UpscalerQuality::NativeAA:
                    return 1.0f;
                case UpscalerQuality::UltraQualityPlus:
                    return 1.0f / 1.3f;
                case UpscalerQuality::UltraQuality:
                    return 1.0f / 1.5f;
                case UpscalerQuality::Quality:
                    return 1.0f / 1.7f;
                case UpscalerQuality::Balanced:
                    return 1.0f / 2.0f;
                case UpscalerQuality::Performance:
                    return 1.0f / 2.3f;
                case UpscalerQuality::UltraPerformance:
                    return 1.0f / 3.0f;
            }
            return 1.0f;
        }

        // FSR 3.1 integration guide: per-axis scale factors. FSR has no
        // separate Ultra Quality levels, so they use the nearest factors.
        switch (quality)
        {
            case UpscalerQuality::NativeAA:
                return 1.0f;
            case UpscalerQuality::UltraQualityPlus:
                return 1.0f / 1.3f;
            case UpscalerQuality::UltraQuality:
                return 1.0f / 1.5f;
            case UpscalerQuality::Quality:
                return 1.0f / 1.5f;
            case UpscalerQuality::Balanced:
                return 1.0f / 1.7f;
            case UpscalerQuality::Performance:
                return 0.5f;
            case UpscalerQuality::UltraPerformance:
                return 1.0f / 3.0f;
        }
        return 1.0f;
    }

} // namespace FREYA_NAMESPACE
