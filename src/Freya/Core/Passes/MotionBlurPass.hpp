#pragma once

#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

#include <Skirnir/Skirnir.hpp>
#include <vulkan/vulkan.hpp>

#include <cstdint>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// Tunables of the motion blur pass (see RenderFlags::MotionBlur).
    struct MotionBlurParams
    {
        float shutter   = 0.5f;  ///< Fraction of the frame interval blurred.
        float maxPixels = 24.0f; ///< Clamp on the blur length, in pixels.
        /// Jitter carried by the velocity (previous - current jitter, in
        /// render pixels), removed before blurring. Zero without jitter.
        float jitterX = 0.0f;
        float jitterY = 0.0f;
    };

    /**
     * @brief Motion blur on the opaque HDR scene colour.
     *
     * Copies the scene to a per-frame scratch image, then draws a fullscreen
     * pass that averages scene samples along the G-buffer velocity and writes
     * the result back into the scene image. The scene is left in
     * eColorAttachmentOptimal, the layout the deferred pass hands over, so the
     * translucent, bloom and composite stages see the blurred image unchanged.
     *
     * Pixels without velocity (sky, anything the G-buffer did not write) are
     * not blurred. The pass owns every Vulkan object it was built with.
     */
    class MotionBlurPass
    {
      public:
        /// Push constants of Shaders/Post/motion_blur.frag.
        struct PushConstants
        {
            float texelX;
            float texelY;
            float shutter;
            float maxPixels;
            float jitterX;
            float jitterY;
        };

        MotionBlurPass(const skr::Arc<Device>& device,
                       vk::Extent2D            extent,
                       vk::RenderPass          renderPass,
                       vk::PipelineLayout      pipelineLayout,
                       vk::Pipeline            pipeline,
                       vk::DescriptorSetLayout setLayout,
                       vk::DescriptorPool      descriptorPool,
                       std::vector<vk::DescriptorSet>
                           sets,
                       std::vector<skr::Arc<Image>>
                                   copyImages,
                       vk::Sampler linearSampler,
                       vk::Sampler nearestSampler);

        ~MotionBlurPass();

        MotionBlurPass(const MotionBlurPass&)            = delete;
        MotionBlurPass& operator=(const MotionBlurPass&) = delete;

        /// Blurs `scene` in place using `velocity` (both of frame
        /// `frameIndex`).
        void Apply(const skr::Arc<CommandPool>& commandPool,
                   std::uint32_t                frameIndex,
                   const skr::Arc<Image>&       scene,
                   const skr::Arc<Image>&       velocity,
                   const MotionBlurParams&      params);

      private:
        void ensureFramebuffer(std::uint32_t          slot,
                               const skr::Arc<Image>& scene);

        skr::Arc<Device>               mDevice;
        vk::Extent2D                   mExtent;
        vk::RenderPass                 mRenderPass;
        vk::PipelineLayout             mPipelineLayout;
        vk::Pipeline                   mPipeline;
        vk::DescriptorSetLayout        mSetLayout;
        vk::DescriptorPool             mDescriptorPool;
        std::vector<vk::DescriptorSet> mSets;
        std::vector<skr::Arc<Image>>   mCopyImages;
        vk::Sampler                    mLinearSampler;
        vk::Sampler                    mNearestSampler;

        /// One framebuffer per frame slot, rebuilt when the scene view changes.
        std::vector<vk::Framebuffer> mFramebuffers;
        std::vector<vk::ImageView>   mFramebufferViews;
    };
} // namespace FREYA_NAMESPACE
