#pragma once

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Math/Math.hpp"

#include <array>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Per-frame cloud parameters read by cloud_march.comp (binding 0 of
     * set 0). Std140 mirror of `CloudBlock` in the shader: keep both in sync.
     */
    struct CloudUniforms
    {
        Mat4 invViewProjection = Mat4(1.0f); ///< inverse of projection * view
        Vec4 cameraPosition    = Vec4(0.0f); ///< xyz world
        /// xyz unit toward the sun (+Y up), w = sun intensity (0 = no sun)
        Vec4 sunDirection = Vec4(0.0f);
        Vec4 zenith       = Vec4(0.0f); ///< rgb, w = sky intensity
        Vec4 horizon      = Vec4(0.0f); ///< rgb
        /// x altitude, y thickness, z coverage, w density (metres, 0..1)
        Vec4 layer = Vec4(0.0f);
        /// x scale, y detail, z steps, w = reverse-Z depth (1) or not (0)
        Vec4 shaping = Vec4(0.0f);
        Vec4 tint    = Vec4(0.0f); ///< rgb albedo tint
        /// xy metres the clouds have drifted with the wind (CloudOffset)
        Vec4 drift = Vec4(0.0f);
        /// xy output size in texels; written by CloudPass::Execute
        Vec4 outputSize = Vec4(0.0f);
        /// x cluster exponent, y min size, z max size, w clumping
        Vec4 distribution = Vec4(1.9f, 300.0f, 4000.0f, 0.6f);
        /// x cloud type, y seed, z region count
        Vec4 weather = Vec4(0.75f, 1.0f, 0.0f, 0.0f);
        /// Physical windows: rgb = the sun's lux, w = 1
        Vec4 sunLight = Vec4(0.0f);
        /// CloudRegionData[8] of Include/cloud_regions.inc: area then values.
        struct Region
        {
            Vec4 area;   ///< xy centre, z radius, w falloff
            Vec4 values; ///< x coverage, y density, z type
        } regions[8] {};
    };
    static_assert(sizeof(CloudUniforms) == 512,
                  "CloudUniforms must match CloudBlock in cloud_march.comp");

    /// Push constants of cloud_weather.comp (WeatherPush). 24 bytes.
    struct CloudWeatherPush
    {
        float         distribution[4]; ///< b, min size, max size, clumping
        std::uint32_t seed;
        std::uint32_t mode; ///< 0 cells, 1 generate, 2 histogram, 3 remap
    };
    static_assert(
        sizeof(CloudWeatherPush) == 24,
        "CloudWeatherPush must match WeatherPush in cloud_weather.comp");

    /// Vulkan handles and noise volumes of a CloudPass, handed over by the
    /// builder.
    struct CloudResources
    {
        vk::Pipeline            pipeline {};
        vk::PipelineLayout      pipelineLayout {};
        vk::DescriptorSetLayout sceneSetLayout {};
        vk::DescriptorSetLayout outputSetLayout {};
        vk::DescriptorPool      descriptorPool {};
        /// Per frame: uniforms, depth, shape and detail (set 0).
        std::vector<vk::DescriptorSet> sceneSets;
        /// Per frame: the output storage image (set 1).
        std::vector<vk::DescriptorSet> outputSets;
        /// Per frame: the uniform buffer that sceneSets[frame] reads.
        std::vector<skr::Arc<Buffer>> uniformBuffers;
        vk::Sampler                   noiseSampler {};
        /// Noise volumes, kept alive for the pass's lifetime.
        skr::Arc<Image> shape;
        skr::Arc<Image> detail;

        /// Weather map (cloud_weather.comp), rebuilt when the distribution or
        /// the seed changes. Sampled by cloud_march.comp at binding 4 of set 0.
        vk::Pipeline            weatherPipeline {};
        vk::PipelineLayout      weatherPipelineLayout {};
        vk::DescriptorSetLayout weatherSetLayout {};
        vk::DescriptorSet       weatherSet {};
        vk::Sampler             weatherSampler {};
        skr::Arc<Image>         weatherRaw;   ///< rgba32f 1024^2, passes 1-3
        skr::Arc<Image>         weatherMap;   ///< rgba8 1024^2, the output
        skr::Arc<Buffer>        weatherBins;  ///< 1024 uint histogram
        skr::Arc<Buffer>        weatherCells; ///< 256 vec4, parent cells
    };

    /**
     * @brief Volumetric cloud layer: a half-resolution compute march per frame
     * that writes in-scattered radiance (rgb) and transmittance (a) of the
     * clouds over the sky. composing.frag blends it over sky pixels only.
     *
     * Each frame in flight owns its output, so the GPU never writes the image
     * the composite of an earlier frame still reads. The pass is created when
     * clouds are first enabled and destroyed when they are turned off; the
     * noise volumes are baked once, at creation.
     */
    class CloudPass
    {
      public:
        CloudPass(const skr::Arc<Device>& device, CloudResources resources,
                  std::uint32_t frameCount);

        ~CloudPass();

        CloudPass(const CloudPass&)            = delete;
        CloudPass& operator=(const CloudPass&) = delete;

        /// Re-creates the outputs when the render extent changes. The output
        /// is half the render extent, rounded up. Cheap otherwise.
        void Resize(vk::Extent2D renderExtent);

        /**
         * @brief Records the march for one frame. Call before the composite of
         * the frame, outside any render pass.
         *
         * @param depthView Deferred scene depth of the frame, read in
         *        DepthStencilReadOnlyOptimal. Empty depth means sky.
         * @param depthSampler Nearest, clamp-to-edge sampler for depthView.
         */
        void Execute(const skr::Arc<CommandPool>& commandPool,
                     std::uint32_t frameIndex, vk::ImageView depthView,
                     vk::Sampler depthSampler, const CloudUniforms& uniforms);

        /// The frame's output (GENERAL layout while the frame runs).
        [[nodiscard]] skr::Arc<Image> GetOutputImage(
            std::uint32_t frameIndex) const;

        [[nodiscard]] vk::Extent2D GetOutputExtent() const { return mExtent; }

      private:
        void createOutputs(vk::Extent2D extent);
        void rebuildWeather(const skr::Arc<CommandPool>& commandPool,
                            const CloudUniforms&         uniforms);

        skr::Arc<Device>             mDevice;
        CloudResources               mResources;
        std::uint32_t                mFrameCount = 0;
        vk::Extent2D                 mExtent {};
        std::vector<skr::Arc<Image>> mOutputs;
        /// False until the frame's output has been moved to GENERAL.
        std::vector<bool> mInitialized;
        /// Inputs of the current weather map; a change rebuilds it. Coverage,
        /// regions and drift are not inputs: they change every frame.
        bool                 mWeatherBuilt = false;
        std::array<float, 4> mWeatherDistribution {};
        std::uint32_t        mWeatherSeed = 0;
    };
} // namespace FREYA_NAMESPACE
