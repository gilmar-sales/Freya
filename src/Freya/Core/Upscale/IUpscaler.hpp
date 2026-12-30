#pragma once

#include "Freya/Core/StageContext.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Internal/VulkanCompat.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Inputs of one temporal upscale, gathered from the frame.
     *
     * Colour, depth and velocity are at render resolution. Colour is linear
     * HDR, before tonemapping. The velocity is the G-buffer motion vector
     * without jitter.
     */
    struct UpscaleFrameInputs
    {
        skr::Arc<Image> sceneColor;
        skr::Arc<Image> depth;
        skr::Arc<Image> velocity;
        /// R8 render-resolution coverage of translucents and billboards (1 =
        /// the pixel has no valid motion vector and must not reuse history).
        /// Null when no mask was produced this frame.
        skr::Arc<Image> reactiveMask;
        /// R8 translucent coverage for FSR's transparency and composition
        /// mask (history protection). Null when no mask was produced.
        skr::Arc<Image> transparencyComposition;

        Extent2D renderExtent {};
        Extent2D outputExtent {};

        /// Sub-pixel jitter applied to the projection this frame, in render
        /// pixels. Zero for upscalers without jitter.
        Vec2 jitterPixels { 0.0f, 0.0f };

        float cameraNear        = 0.1f;
        float cameraFar         = 1000.0f;
        float cameraFovYRadians = 0.785398f; ///< vertical FOV (45 degrees)
        /// Frame interval in milliseconds, used by temporal history.
        float frameTimeDeltaMs = 16.7f;
        /// Factor already in the scene color (Physical windows), for
        /// upscalers that undo it to keep their history when it changes.
        float preExposure = 1.0f;

        /// Drop the temporal history: first frame, resize, camera cut.
        bool resetHistory = false;

        std::uint32_t frameIndex = 0;
    };

    /**
     * @brief Temporal upscaler backend (FSR 3.1 today; XeSS later).
     *
     * One instance per Renderer. Size-dependent resources are rebuilt in
     * Resize, which is called from the frame stages' Rebuild. Each backend
     * owns its SDK context and any history images it needs.
     */
    class IUpscaler
    {
      public:
        virtual ~IUpscaler() = default;

        [[nodiscard]] virtual UpscalerKind Kind() const = 0;
        [[nodiscard]] virtual const char*  Name() const = 0;

        /**
         * @brief Recreates the size-dependent resources for a new pair of
         * render and output extents.
         */
        virtual void Resize(Extent2D renderExtent, Extent2D outputExtent) = 0;

        /**
         * @brief Number of jitter phases the backend needs for the given
         * scale. Zero means the backend does not use jitter.
         */
        [[nodiscard]] virtual std::uint32_t JitterPhaseCount(
            Extent2D renderExtent, Extent2D outputExtent) const = 0;

        /**
         * @brief True when the backend wants motion vectors that include the
         * projection jitter and cancels it itself (FSR with
         * FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION). False when
         * motion vectors must be jitter-free (XeSS).
         */
        [[nodiscard]] virtual bool MotionIncludesJitter() const = 0;

        /**
         * @brief Input (render) extent this backend needs for an output size
         * and quality. The renderer sizes the scene from it, so the scene and
         * the backend always agree.
         */
        [[nodiscard]] virtual Extent2D QueryRenderExtent(
            Extent2D outputExtent, UpscalerQuality quality) const = 0;

        /**
         * @brief Records the upscale of one frame into commandBuffer.
         */
        virtual void Execute(vk::CommandBuffer         commandBuffer,
                             const UpscaleFrameInputs& inputs) = 0;

        /**
         * @brief Image at output resolution written by the last Execute.
         */
        [[nodiscard]] virtual skr::Arc<Image> GetOutputImage(
            std::uint32_t frameIndex) const = 0;
    };

} // namespace FREYA_NAMESPACE
