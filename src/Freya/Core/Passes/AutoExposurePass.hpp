#pragma once

#include "Freya/Core/Passes/AutoExposureMath.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

#include <vulkan/vulkan.hpp>

#include <optional>

namespace FREYA_NAMESPACE
{
    /// Vulkan handles owned by an AutoExposurePass, handed over by the
    /// builder.
    struct AutoExposureResources
    {
        vk::Pipeline                   histogramPipeline {};
        vk::Pipeline                   resolvePipeline {};
        vk::PipelineLayout             histogramLayout {};
        vk::PipelineLayout             resolveLayout {};
        vk::DescriptorSetLayout        histogramSetLayout {};
        vk::DescriptorSetLayout        resolveSetLayout {};
        vk::DescriptorPool             descriptorPool {};
        std::vector<vk::DescriptorSet> histogramSets;
        std::vector<vk::DescriptorSet> resolveSets;
        /// Global histogram (256 x uint), cleared every frame.
        skr::Arc<Buffer> histogram;
        /// Adapted exposure EV, carried from frame to frame.
        skr::Arc<Buffer> state;
        /// Multiplier per frame in flight, read by the composite.
        std::vector<skr::Arc<Buffer>> results;
    };

    /**
     * @brief Auto exposure: luminance histogram of the scene, then a single
     * resolve that adapts the exposure over time.
     *
     * The output is a multiplier per frame in flight (1.0 at start) that the
     * composite applies before tonemapping. In a Physical window the metered
     * exposure is also read back, to pre-expose a later frame.
     */
    class AutoExposurePass
    {
      public:
        AutoExposurePass(const skr::Arc<Device>& device,
                         AutoExposureResources   resources,
                         std::uint32_t           frameCount);

        ~AutoExposurePass();

        AutoExposurePass(const AutoExposurePass&)            = delete;
        AutoExposurePass& operator=(const AutoExposurePass&) = delete;

        /**
         * @brief Records histogram + resolve for one frame.
         *
         * @param sceneImage Shader-readable HDR scene colour of @p extent
         * @param sampler    Any linear sampler (the histogram uses texelFetch)
         * @param deltaSeconds Real time since the previous frame
         */
        void Execute(const skr::Arc<CommandPool>& commandPool,
                     std::uint32_t                frameIndex,
                     const skr::Arc<Image>& sceneImage, vk::Sampler sampler,
                     vk::Extent2D extent, const AutoExposureParams& params,
                     float deltaSeconds);

        /**
         * @brief Records the "disabled" output: multiplier 1.0 for this frame
         * and the adapted state reset to 0 EV, so re-enabling starts neutral.
         * Runs no histogram or resolve work.
         */
        void ResetOutput(const skr::Arc<CommandPool>& commandPool,
                         std::uint32_t                frameIndex);

        /// Exposure metered the last time this frame slot ran, or nothing.
        /// Only call once the slot's work has retired.
        [[nodiscard]] std::optional<float> ReadExposure(
            std::uint32_t frameIndex) const;

        /// The next resolve jumps to its target (camera cut).
        void ResetHistory() { mSnapFrames = mFrameCount + 1; }

        /// Buffer holding the frame's multiplier (its first float).
        [[nodiscard]] skr::Arc<Buffer> GetExposureBuffer(
            std::uint32_t frameIndex) const;

      private:
        void bindScene(std::uint32_t          frameIndex,
                       const skr::Arc<Image>& sceneImage, vk::Sampler sampler);

        skr::Arc<Device>      mDevice;
        std::uint32_t         mFrameCount = 0;
        AutoExposureResources mResources;

        /// Scene view bound to each frame's histogram set (cache).
        std::vector<vk::ImageView> mBoundScene;
        std::vector<vk::Sampler>   mBoundSampler;

        /// Slots whose result buffer holds a metered exposure.
        std::vector<bool> mMetered;
        /// Nothing was metered yet: a Physical window has no value to adapt
        /// from.
        bool mEmpty = true;
        /// Resolves left that jump to the target. More than one: the first
        /// metering may be of a clipped frame, pre-exposed far from it.
        std::uint32_t mSnapFrames = 0;
    };
} // namespace FREYA_NAMESPACE
