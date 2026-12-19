#pragma once

#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/WindowOptions.hpp"

#include <vector>

namespace FREYA_NAMESPACE
{
    class BloomPass
    {
      public:
        BloomPass(const skr::Arc<Device>&        device,
                  const skr::Arc<WindowOptions>& options) :
            mDevice(device), mWindowOptions(options),
            mQuality(options->bloomQuality),
            mDivisor(options->bloomResolutionDivisor)
        {
        }
        ~BloomPass();

        [[nodiscard]] skr::Arc<Image> GetBloomUpImage(
            std::uint32_t frameIndex) const;

        [[nodiscard]] bool MatchesOptions() const
        {
            return mQuality == mWindowOptions->bloomQuality &&
                   mDivisor == mWindowOptions->bloomResolutionDivisor;
        }

        /// Record after waiting for this frame's fence. The scene descriptor
        /// belongs to this frame and may change when the HDR source changes.
        void Record(const skr::Arc<CommandPool>& commandPool,
                    std::uint32_t frameIndex, const skr::Arc<Image>& scene);

      private:
        friend class BloomPassBuilder;

        struct Level
        {
            vk::Extent2D      extent;
            skr::Arc<Image>   image;
            vk::Framebuffer   framebuffer;
            vk::DescriptorSet sampled;
        };

        struct Frame
        {
            vk::DescriptorSet  scene;
            vk::ImageView      source;
            std::vector<Level> levels;
        };

        struct Push
        {
            float threshold;
            float extractScale;
            float scatter;
            float filterRadius;
        };

        void BindImage(vk::DescriptorSet set, vk::ImageView view) const;

        skr::Arc<Device>        mDevice;
        skr::Arc<WindowOptions> mWindowOptions;
        BloomQuality            mQuality;
        std::uint32_t           mDivisor;
        std::vector<Frame>      mFrames;

        vk::RenderPass          mWritePass;
        vk::RenderPass          mBlendPass;
        vk::PipelineLayout      mPipelineLayout;
        vk::Pipeline            mThreshold;
        vk::Pipeline            mDownsample;
        vk::Pipeline            mUpsample;
        vk::DescriptorPool      mDescriptorPool;
        vk::DescriptorSetLayout mDescriptorSetLayout;
        vk::Sampler             mSampler;
    };
} // namespace FREYA_NAMESPACE
