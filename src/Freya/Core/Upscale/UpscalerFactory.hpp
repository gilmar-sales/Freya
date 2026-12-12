#pragma once

#include "Freya/Core/Upscale/IUpscaler.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    class Device;

    /**
     * @brief Creates the backend for an UpscalerKind.
     *
     * Returns nullptr for UpscalerKind::None, and for a kind whose runtime is
     * not available on this machine (for example FSR 3.1 without the Windows
     * runtime DLL). The caller then renders without upscaling.
     *
     * @param device        Logical device the backend runs on.
     * @param serviceProvider Renderer services (must outlive the backend).
     * @param reverseZ      Depth buffer is inverted.
     * @param frameCount    Frames in flight (one output image each).
     * @param quality       Quality preset (XeSS fixes its scale from it).
     */
    [[nodiscard]] skr::Arc<IUpscaler> CreateUpscaler(
        UpscalerKind            kind,
        const skr::Arc<Device>& device,
        skr::ServiceProvider&   serviceProvider,
        bool                    reverseZ,
        std::uint32_t           frameCount,
        UpscalerQuality         quality);

    /**
     * @brief True when the backend for kind can run on this machine. When
     * false the renderer keeps the scene at the output resolution.
     */
    [[nodiscard]] bool UpscalerAvailable(UpscalerKind kind);

    /**
     * @brief Render scale factor of a preset for a backend: the scene renders
     * at output / factor per axis (1.0 for NativeAA). XeSS uses its 1.3+
     * factors, FSR its integration-guide factors.
     */
    [[nodiscard]] float UpscalerRenderScale(UpscalerKind    kind,
                                            UpscalerQuality quality);

} // namespace FREYA_NAMESPACE
