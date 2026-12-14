#pragma once

#include "Freya/Config.hpp"

#if FREYA_HAS_XESS

    #include "Freya/Core/Upscale/IUpscaler.hpp"
    #include "Freya/WindowOptions.hpp"

    #include <xess/xess_vk.h>

    #include <cstdint>
    #include <vector>

namespace FREYA_NAMESPACE
{
    class Device;

    /**
     * @brief Intel XeSS super resolution through the Vulkan API.
     *
     * libxess.dll is loaded at runtime (see XessRuntime). Motion vectors are
     * low-resolution, in pixels, previous - current, and carry no jitter, as
     * XeSS requires. The depth buffer is read for the motion-vector upsampling.
     */
    class XessUpscaler final : public IUpscaler
    {
      public:
        /**
         * @param device      Logical device the context is created on.
         * @param serviceProvider Renderer services (instance, image builder).
         *                    Must outlive the upscaler.
         * @param reverseZ    Depth is inverted ([1..0]).
         * @param frameCount  Output images, one per frame in flight.
         * @param quality     Quality preset; its scale must match the render
         *                    extent passed to Resize.
         */
        XessUpscaler(const skr::Arc<Device>& device,
                     skr::ServiceProvider&   serviceProvider,
                     bool                    reverseZ,
                     std::uint32_t           frameCount,
                     UpscalerQuality         quality);
        ~XessUpscaler() override;

        XessUpscaler(const XessUpscaler&)            = delete;
        XessUpscaler& operator=(const XessUpscaler&) = delete;

        /// True when a context was created and initialised (after Resize).
        [[nodiscard]] bool IsAvailable() const { return mContext != nullptr; }

        [[nodiscard]] UpscalerKind Kind() const override
        {
            return UpscalerKind::Xess;
        }
        [[nodiscard]] const char* Name() const override { return "XeSS"; }

        void Resize(Extent2D renderExtent, Extent2D outputExtent) override;

        [[nodiscard]] std::uint32_t JitterPhaseCount(
            Extent2D renderExtent, Extent2D outputExtent) const override;

        [[nodiscard]] bool MotionIncludesJitter() const override
        {
            return false;
        }

        [[nodiscard]] Extent2D QueryRenderExtent(
            Extent2D outputExtent, UpscalerQuality quality) const override;

        void Execute(vk::CommandBuffer         commandBuffer,
                     const UpscaleFrameInputs& inputs) override;

        [[nodiscard]] skr::Arc<Image> GetOutputImage(
            std::uint32_t frameIndex) const override;

      private:
        void destroyContext();

        skr::Arc<Device>      mDevice;
        skr::ServiceProvider* mServiceProvider;
        bool                  mReverseZ;
        std::uint32_t         mFrameCount;
        UpscalerQuality       mQuality;

        xess_context_handle_t mContext = nullptr;

        std::vector<skr::Arc<Image>> mOutputs;
        Extent2D                     mRenderExtent {};
        Extent2D                     mOutputExtent {};

        /// Set on create and resize: the next dispatch resets the history.
        bool mResetHistory = true;
    };

} // namespace FREYA_NAMESPACE

#endif
