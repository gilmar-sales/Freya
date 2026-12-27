#pragma once

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/WindowOptions.hpp"

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    struct alignas(256) SsaoCameraBuffer
    {
        alignas(64) Mat4 invProjection {};
        alignas(64) Mat4 view {};
        alignas(64) Mat4 projection {};
        alignas(16) Vec4 params {}; ///< radius, bias, power, intensity
        alignas(16) Vec4 res {};    ///< invRes.xy, reverseZ, unused
    };

    /**
     * Half-resolution SSAO + bilateral blur (LearnOpenGL hemisphere).
     * Output is R8 AO sampled by lighting (binding 15) with linear upsample.
     */
    class SsaoPass
    {
      public:
        /// Depth/normal pairs with their own descriptor sets and camera slice.
        /// Each frame slot has its own G-buffer, so this covers the frames in
        /// flight without rewriting sets the GPU is still reading.
        static constexpr std::uint32_t kMaxBindings = 8;

        struct Binding
        {
            vk::ImageView     depthView;
            vk::ImageView     normalView;
            vk::DescriptorSet ssaoSet;
            vk::DescriptorSet blurSetH;
            vk::DescriptorSet blurSetV;
        };

        SsaoPass(
            const skr::Arc<Device>&        device,
            const skr::Arc<WindowOptions>& freyaOptions,
            vk::PipelineLayout ssaoPipelineLayout, vk::Pipeline ssaoPipeline,
            vk::PipelineLayout blurPipelineLayout, vk::Pipeline blurPipeline,
            vk::DescriptorSetLayout                  ssaoSetLayout,
            vk::DescriptorSetLayout                  blurSetLayout,
            vk::DescriptorPool                       descriptorPool,
            const std::array<Binding, kMaxBindings>& bindings,
            const skr::Arc<Buffer>& cameraBuffer, vk::Sampler nearestSampler,
            vk::Sampler noiseSampler, vk::Sampler linearSampler,
            const skr::Arc<Image>&                ssaoRawImage,
            const std::array<skr::Arc<Image>, 2>& blurImages,
            const skr::Arc<Image>& noiseImage, vk::Extent2D fullExtent,
            vk::Extent2D ssaoExtent);

        ~SsaoPass();

        /// Post bilateral-blur AO (binding used by lighting by default).
        skr::Arc<Image> GetOutputImage() const { return mBlurImages[1]; }

        /// Pre-blur AO (useful for SSAO debug visualization).
        skr::Arc<Image> GetRawImage() const { return mSsaoRawImage; }

        void Dispatch(const skr::Arc<CommandPool>& commandPool,
                      const skr::Arc<Image>&       depthImage,
                      const skr::Arc<Image>& normalImage, const Mat4& view,
                      const Mat4& projection, bool reverseZ,
                      float radius = 0.5f, float bias = 0.025f,
                      float power = 1.5f, float intensity = 0.5f) const;

      private:
        /// Index of the binding for these views, writing it on first use.
        std::uint32_t ensureDescriptors(
            const skr::Arc<Image>& depthImage,
            const skr::Arc<Image>& normalImage) const;

        void barrierColor(const skr::Arc<CommandPool>& commandPool,
                          vk::Image image, vk::ImageLayout oldLayout,
                          vk::ImageLayout newLayout, vk::AccessFlags srcAccess,
                          vk::AccessFlags        dstAccess,
                          vk::PipelineStageFlags srcStage,
                          vk::PipelineStageFlags dstStage) const;

        skr::Arc<Device>        mDevice;
        skr::Arc<WindowOptions> mWindowOptions;

        vk::PipelineLayout mSsaoPipelineLayout;
        vk::Pipeline       mSsaoPipeline;
        vk::PipelineLayout mBlurPipelineLayout;
        vk::Pipeline       mBlurPipeline;

        vk::DescriptorSetLayout mSsaoSetLayout;
        vk::DescriptorSetLayout mBlurSetLayout;
        vk::DescriptorPool      mDescriptorPool;

        skr::Arc<Buffer>               mCameraBuffer;
        vk::Sampler                    mNearestSampler;
        vk::Sampler                    mNoiseSampler;
        vk::Sampler                    mLinearSampler;
        skr::Arc<Image>                mSsaoRawImage;
        std::array<skr::Arc<Image>, 2> mBlurImages;
        skr::Arc<Image>                mNoiseImage;
        vk::Extent2D                   mFullExtent;
        vk::Extent2D                   mSsaoExtent;

        /// Views stay valid until rebuildSceneResources, which also rebuilds
        /// this pass.
        mutable std::array<Binding, kMaxBindings> mBindings;
        mutable std::uint32_t                     mBindingCount = 0;
    };
} // namespace FREYA_NAMESPACE
