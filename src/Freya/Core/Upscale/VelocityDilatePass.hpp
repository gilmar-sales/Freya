#pragma once

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// Push constants of Shaders/Post/velocity_dilate.comp (same layout).
    struct VelocityDilatePushConstants
    {
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t reverseZ;
    };

    /**
     * @brief Foremost-surface velocity for the upscaler: each render pixel
     * takes the velocity of the nearest depth in its 3x3 neighbourhood, and
     * translucent pixels blend in the translucent layer's own velocity by
     * its coverage.
     *
     * Reads the deferred depth and velocity of the frame (both already
     * shader-readable) and writes an RG16F image per frame in flight. The
     * descriptor set of a frame is rewritten at each Execute, because the
     * deferred images are only known there.
     */
    class VelocityDilatePass
    {
      public:
        VelocityDilatePass(const skr::Arc<Device>& device,
                           vk::PipelineLayout      pipelineLayout,
                           vk::Pipeline            pipeline,
                           vk::DescriptorSetLayout setLayout,
                           vk::DescriptorPool      descriptorPool,
                           std::vector<vk::DescriptorSet>
                               sets,
                           std::vector<skr::Arc<Image>>
                                    outputs,
                           Extent2D extent);
        ~VelocityDilatePass();

        VelocityDilatePass(const VelocityDilatePass&)            = delete;
        VelocityDilatePass& operator=(const VelocityDilatePass&) = delete;

        /// Dilated motion vectors of a frame in flight (RG16F).
        [[nodiscard]] skr::Arc<Image> GetOutputImage(std::uint32_t frame) const;

        /**
         * @brief Records the dilation of one frame.
         * @param reverseZ True when the depth buffer is inverted.
         */
        void Execute(vk::CommandBuffer      commandBuffer,
                     std::uint32_t          frameIndex,
                     const skr::Arc<Image>& depth,
                     const skr::Arc<Image>& velocity,
                     const skr::Arc<Image>& translucentVelocity,
                     const skr::Arc<Image>& coverage,
                     bool                   reverseZ) const;

      private:
        skr::Arc<Device>               mDevice;
        vk::PipelineLayout             mPipelineLayout;
        vk::Pipeline                   mPipeline;
        vk::DescriptorSetLayout        mSetLayout;
        vk::DescriptorPool             mDescriptorPool;
        std::vector<vk::DescriptorSet> mSets;
        std::vector<skr::Arc<Image>>   mOutputs;
        Extent2D                       mExtent {};
    };

} // namespace FREYA_NAMESPACE
