#pragma once

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/Math/Math.hpp"
#include "Freya/WindowOptions.hpp"

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Per-frame sky parameters read by composing.frag (binding 4).
     *
     * Std140 mirror of `SkyBlock` in the shader: keep both in sync. All colours
     * are linear; the sky radiance is tonemapped with the scene.
     */
    struct SkyUniforms
    {
        /// Inverse of projection * view. Direction comes from two depths
        /// (0.25 and 0.75) so it does not depend on the camera position.
        Mat4 invViewProjection = Mat4(1.0f);
        Vec4 zenith            = Vec4(0.0f); ///< rgb, w = intensity
        Vec4 horizon           = Vec4(0.0f); ///< rgb
        Vec4 ground            = Vec4(0.0f); ///< rgb
        /// xyz = sun direction (unit, +Y up; zero means no sun), w = sun
        /// intensity
        Vec4 sunDirection = Vec4(0.0f);
        /// x = procedural sky on, y = reverse-Z depth, z/w = sky fade
        /// start/end distance (off while w <= z)
        Vec4 params         = Vec4(0.0f);
        Vec4 cameraPosition = Vec4(0.0f); ///< xyz world, sky fade and fog
        /// x density (0 = no sky fog), y height falloff, z base, w start
        Vec4 fogParams = Vec4(0.0f);
        Vec4 fogColor  = Vec4(0.0f); ///< rgb in-scatter, w sun in-scatter
        /// xyz toward the sun, w cloud layer altitude (0 = no clouds)
        Vec4 fogSun = Vec4(0.0f);
        /// rgb scale of the sun terms of the sky fog (the sun's lux / 4 pi in
        /// a Physical window)
        Vec4 sunColor = Vec4(1.0f, 1.0f, 1.0f, 0.0f);
    };

    class CompositePass
    {
      public:
        CompositePass(
            const skr::Arc<Device>&        device,
            const skr::Arc<WindowOptions>& freyaOptions,
            const skr::Arc<Surface>& surface, vk::RenderPass renderPass,
            vk::PipelineLayout pipelineLayout, vk::Pipeline compositePipeline,
            const std::vector<vk::Framebuffer>&   framebuffers,
            vk::DescriptorPool                    descriptorPool,
            const vk::DescriptorSetLayout         descriptorSetLayout,
            const std::vector<vk::DescriptorSet>& descriptorSets,
            vk::Sampler cloudSampler, const skr::Arc<Image>& cloudFallback,
            const skr::Arc<Image>& backgroundFallback);

        ~CompositePass();

        vk::RenderPass& GetRenderPass() { return mRenderPass; }

        vk::Pipeline& GetPipeline() { return mCompositePipeline; }

        std::size_t GetFramebufferCount() const { return mFramebuffers.size(); }
        vk::Framebuffer& GetFramebuffer(std::size_t index)
        {
            return mFramebuffers[index];
        }

        void Begin(const skr::Arc<SwapChain>    swapChain,
                   const skr::Arc<CommandPool>& commandPool,
                   const vk::ClearValue&        clearColor,
                   const DebugRegion& region = DebugLabel::Composite) const;

        /**
         * @brief Begin composite into a custom framebuffer (e.g. RenderTarget).
         *
         * @param renderPass Compatible with this pass's pipeline render pass
         * @param framebuffer Destination framebuffer
         * @param extent      Render area extent
         */
        void Begin(vk::RenderPass renderPass, vk::Framebuffer framebuffer,
                   vk::Extent2D                 extent,
                   const skr::Arc<CommandPool>& commandPool,
                   const vk::ClearValue&        clearColor,
                   const DebugRegion& region = DebugLabel::Composite) const;

        void BindPipeline(const skr::Arc<CommandPool>& commandPool,
                          std::uint32_t                frameIndex) const;

        /**
         * @param tonemapHdr 1.0 applies ACES+gamma (deferred HDR Scene Color);
         *                   0.0 leaves LDR inputs untouched (forward).
         * @param coverageBackground When set, alpha comes from the scene
         *                   coverage composited over this straight RGBA
         *                   color (model preview); null = opaque output.
         * @param reverseZ Depth convention of the bound depth image.
         * @param skyBackground When set (and coverageBackground is not), the
         *                   output stays opaque and this color's rgb fills
         *                   the sky (window). Both need the depth bound.
         */
        void DrawFullscreenTriangle(
            const skr::Arc<CommandPool>& commandPool, float tonemapHdr = 0.0f,
            float blur = 0.f, const Vec4* coverageBackground = nullptr,
            bool reverseZ = false, const Vec4* skyBackground = nullptr) const;

        void End(const skr::Arc<CommandPool> commandPool) const;

        void UpdateDescriptorSet(
            std::uint32_t frameIndex, const skr::Arc<Image>& sceneImage,
            const skr::Arc<Image>& bloomImage, vk::Sampler sampler,
            const skr::Arc<Image>& depthImage   = {},
            vk::Sampler            depthSampler = {});

        /**
         * @brief Binds the auto exposure multiplier (one float) of a frame.
         *
         * The builder binds a 1.0 fallback for every frame, so the composite
         * is valid without auto exposure. The buffer is kept alive here.
         */
        void SetExposureBuffer(std::uint32_t           frameIndex,
                               const skr::Arc<Buffer>& exposure);

        /**
         * @brief Binds the sky uniform buffer (binding 4) of a frame.
         *
         * The builder binds a zeroed buffer, which keeps the sky off. The
         * buffer is kept alive here.
         */
        void SetSkyBuffer(std::uint32_t           frameIndex,
                          const skr::Arc<Buffer>& sky);

        /// Uploads this frame's sky parameters. Call once the frame's fence has
        /// signalled.
        void UpdateSky(std::uint32_t frameIndex, const SkyUniforms& sky);

        /**
         * @brief Binds the cloud layer (binding 5) of a frame: the CloudPass
         * output (GENERAL layout), or the 1x1 (0,0,0,1) fallback when null.
         * Sampled over sky pixels only, so the fallback leaves the sky as is.
         * The pass keeps the image alive until the frame rebinds.
         */
        void SetCloudImage(std::uint32_t          frameIndex,
                           const skr::Arc<Image>& cloud);

        /**
         * @brief Binds how much background each pixel lets through (binding
         * 6): the TranslucentPass image, or a 1x1 white fallback when null.
         */
        void SetBackgroundShare(std::uint32_t          frameIndex,
                                const skr::Arc<Image>& share);

      private:
        struct BoundImages
        {
            vk::ImageView scene {};
            vk::ImageView bloom {};
            vk::ImageView depth {};
            vk::Sampler   sampler {};
            vk::Sampler   depthSampler {};
        };

        skr::Arc<Device>        mDevice;
        skr::Arc<WindowOptions> mWindowOptions;
        skr::Arc<Surface>       mSurface;

        vk::RenderPass     mRenderPass;
        vk::PipelineLayout mPipelineLayout;
        vk::Pipeline       mCompositePipeline;

        std::vector<vk::Framebuffer> mFramebuffers;

        vk::DescriptorPool             mDescriptorPool;
        vk::DescriptorSetLayout        mDescriptorSetLayout;
        std::vector<vk::DescriptorSet> mDescriptorSets;
        std::vector<BoundImages>       mBoundImages;
        std::vector<skr::Arc<Buffer>>  mExposureBuffers;
        std::vector<skr::Arc<Buffer>>  mSkyBuffers;

        /// Cloud binding of a frame. Holds the image so the view stays valid.
        struct BoundCloud
        {
            vk::ImageView   view {};
            vk::ImageLayout layout = vk::ImageLayout::eUndefined;
            skr::Arc<Image> image;
        };
        vk::Sampler             mCloudSampler {};
        skr::Arc<Image>         mCloudFallback;
        std::vector<BoundCloud> mBoundClouds;

        skr::Arc<Image>              mBackgroundFallback;
        std::vector<skr::Arc<Image>> mBoundBackgrounds;
    };
} // namespace FREYA_NAMESPACE
