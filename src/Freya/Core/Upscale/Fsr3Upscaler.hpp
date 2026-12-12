#pragma once

#include "Freya/Core/Upscale/IUpscaler.hpp"

#include <cstdint>
#include <vector>

namespace FREYA_NAMESPACE
{
    class Device;

    /**
     * @brief AMD FidelityFX Super Resolution 3.1 through the ffx-api.
     *
     * The FSR runtime is the prebuilt amd_fidelityfx_vk.dll of the FidelityFX
     * SDK, loaded at runtime from the executable's directory. Only Windows
     * ships that binary. Where it is missing, IsAvailable() is false and the
     * factory falls back to native rendering.
     */
    class Fsr3Upscaler final : public IUpscaler
    {
      public:
        /**
         * @param device      Logical device the context is created on.
         * @param serviceProvider Renderer services, used to build the output
         *                    images. Must outlive the upscaler.
         * @param reverseZ    Depth is inverted ([1..0]).
         * @param frameCount  Output images, one per frame in flight.
         */
        Fsr3Upscaler(const skr::Arc<Device>& device,
                     skr::ServiceProvider&   serviceProvider,
                     bool                    reverseZ,
                     std::uint32_t           frameCount);
        ~Fsr3Upscaler() override;

        Fsr3Upscaler(const Fsr3Upscaler&)            = delete;
        Fsr3Upscaler& operator=(const Fsr3Upscaler&) = delete;

        /// True when the FSR runtime DLL can be loaded on this machine.
        [[nodiscard]] static bool IsRuntimeAvailable();

        /// True when a context exists (after a successful Resize).
        [[nodiscard]] bool IsAvailable() const { return mContext != nullptr; }

        [[nodiscard]] UpscalerKind Kind() const override
        {
            return UpscalerKind::Fsr3;
        }
        [[nodiscard]] const char* Name() const override { return "FSR 3.1"; }

        void Resize(Extent2D renderExtent, Extent2D outputExtent) override;

        [[nodiscard]] std::uint32_t JitterPhaseCount(
            Extent2D renderExtent, Extent2D outputExtent) const override;

        [[nodiscard]] bool MotionIncludesJitter() const override
        {
            return true;
        }

        [[nodiscard]] Extent2D QueryRenderExtent(
            Extent2D outputExtent, UpscalerQuality quality) const override;

        void Execute(vk::CommandBuffer         commandBuffer,
                     const UpscaleFrameInputs& inputs) override;

        [[nodiscard]] skr::Arc<Image> GetOutputImage(
            std::uint32_t frameIndex) const override;

        /// ffxReturnCode_t of the last ffxDispatch (FFX_API_RETURN_OK = 0).
        /// Only meaningful after Execute has run at least once.
        [[nodiscard]] std::uint32_t LastDispatchResult() const
        {
            return mLastDispatchResult;
        }

      private:
        void destroyContext();

        skr::Arc<Device>      mDevice;
        skr::ServiceProvider* mServiceProvider = nullptr;
        bool                  mReverseZ        = false;
        std::uint32_t         mFrameCount      = 1;

        /// ffxContext handle. Null when the runtime is unavailable.
        void* mContext = nullptr;

        /// Set on create and resize: the next dispatch resets the history.
        bool mResetHistory = true;

        /// Return code of the last ffxDispatch.
        std::uint32_t mLastDispatchResult = 0;

        Extent2D mRenderExtent {};
        Extent2D mOutputExtent {};

        std::vector<skr::Arc<Image>> mOutputs;
    };

} // namespace FREYA_NAMESPACE
