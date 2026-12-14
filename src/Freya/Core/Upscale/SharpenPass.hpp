#pragma once

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// Push constants of Shaders/Post/sharpen.comp (same layout).
    struct SharpenPushConstants
    {
        float         sharpness;
        std::uint32_t width;
        std::uint32_t height;
    };

    /**
     * @brief RCAS-style sharpening of the upscaler output (Shaders/Post/
     * sharpen.comp). Runs after every upscaler backend, so FSR and XeSS get
     * the same filter. Output is output-resolution and feeds the composite.
     *
     * One input and one output image per frame in flight. Descriptor sets are
     * written once at build time: the upscaler's output images are fixed
     * between Resize calls.
     */
    class SharpenPass
    {
      public:
        SharpenPass(const skr::Arc<Device>& device,
                    vk::PipelineLayout      pipelineLayout,
                    vk::Pipeline            pipeline,
                    vk::DescriptorSetLayout setLayout,
                    vk::DescriptorPool      descriptorPool,
                    std::vector<vk::DescriptorSet>
                        sets,
                    std::vector<skr::Arc<Image>>
                        inputs,
                    std::vector<skr::Arc<Image>>
                             outputs,
                    Extent2D extent);
        ~SharpenPass();

        SharpenPass(const SharpenPass&)            = delete;
        SharpenPass& operator=(const SharpenPass&) = delete;

        /// Sharpened output-resolution image of a frame in flight.
        [[nodiscard]] skr::Arc<Image> GetOutputImage(std::uint32_t frame) const;

        /**
         * @brief Records the sharpen of one frame.
         * @param sharpness 0 copies the input; 1 is the strongest lobe.
         */
        void Execute(vk::CommandBuffer commandBuffer,
                     std::uint32_t     frameIndex,
                     float             sharpness) const;

      private:
        skr::Arc<Device>               mDevice;
        vk::PipelineLayout             mPipelineLayout;
        vk::Pipeline                   mPipeline;
        vk::DescriptorSetLayout        mSetLayout;
        vk::DescriptorPool             mDescriptorPool;
        std::vector<vk::DescriptorSet> mSets;
        std::vector<skr::Arc<Image>>   mInputs;
        std::vector<skr::Arc<Image>>   mOutputs;
        Extent2D                       mExtent {};
    };

} // namespace FREYA_NAMESPACE
