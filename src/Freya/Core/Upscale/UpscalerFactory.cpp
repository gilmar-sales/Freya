#include "Freya/Core/Upscale/UpscalerFactory.hpp"

#include "Freya/Core/Upscale/Fsr3Upscaler.hpp"

namespace FREYA_NAMESPACE
{
    skr::Arc<IUpscaler> CreateUpscaler(const UpscalerKind      kind,
                                       const skr::Arc<Device>& device,
                                       skr::ServiceProvider&   serviceProvider,
                                       const bool              reverseZ,
                                       const std::uint32_t     frameCount)
    {
        switch (kind)
        {
            case UpscalerKind::None:
                return {};
            case UpscalerKind::Fsr3:
                if (!Fsr3Upscaler::IsRuntimeAvailable())
                    return {};
                return skr::MakeArc<Fsr3Upscaler>(
                    device,
                    serviceProvider,
                    reverseZ,
                    frameCount);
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
                return Fsr3Upscaler::IsRuntimeAvailable();
        }
        return false;
    }

    float UpscalerRenderScale(const UpscalerQuality quality)
    {
        // FSR 3.1 integration guide: per-axis scale factors.
        switch (quality)
        {
            case UpscalerQuality::NativeAA:
                return 1.0f;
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
