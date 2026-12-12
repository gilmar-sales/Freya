#pragma once

#include "Freya/Core/Passes/AutoExposureMath.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

#include <vulkan/vulkan.hpp>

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
     * The output is a relative multiplier per frame in flight (one float,
     * 1.0 at start). The composite applies it before tonemapping. Nothing is
     * read back to the CPU.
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
                     const skr::Arc<Image>&       sceneImage,
                     vk::Sampler                  sampler,
                     vk::Extent2D                 extent,
                     const AutoExposureParams&    params,
                     float                        deltaSeconds);

        /**
         * @brief Records the "disabled" output: multiplier 1.0 for this frame
         * and the adapted state reset to 0 EV, so re-enabling starts neutral.
         * Runs no histogram or resolve work.
         */
        void ResetOutput(const skr::Arc<CommandPool>& commandPool,
                         std::uint32_t                frameIndex);

        /// Buffer holding the frame's multiplier (one float).
        [[nodiscard]] skr::Arc<Buffer> GetExposureBuffer(
            std::uint32_t frameIndex) const;

      private:
        void bindScene(std::uint32_t          frameIndex,
                       const skr::Arc<Image>& sceneImage,
                       vk::Sampler            sampler);

        skr::Arc<Device>      mDevice;
        std::uint32_t         mFrameCount = 0;
        AutoExposureResources mResources;

        /// Scene view bound to each frame's histogram set (cache).
        std::vector<vk::ImageView> mBoundScene;
        std::vector<vk::Sampler>   mBoundSampler;
    };
} // namespace FREYA_NAMESPACE
