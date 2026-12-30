#pragma once

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Image-based lighting + LTC LUT resources.
     *
     * Owns the HDR environment as a specular cube map, an equirectangular
     * irradiance map (SH9 is what the shaders evaluate), a BRDF integration
     * LUT, and LTC matrices for rectangular area lights. Specular cube mips
     * are GGX importance-sampled per face (split-sum prefilter); sample them
     * with the reflection direction, `texture(samplerCube, R)`.
     * Built at construction from WindowOptions: the procedural sky when
     * skyMode is Procedural, else the Radiance .hdr path (or a default sky).
     * The specular cube is prefiltered on the GPU (IblBaker); the CPU bakes
     * (irradiance, BRDF LUT) are cached under
     * ./Resources/Environments/.ibl_cache/ with versioned keys (HDR identity =
     * stem + size + mtime).
     */
    class IBLService
    {
      public:
        IBLService(const skr::Arc<Device>&                  device,
                   const skr::Arc<skr::ServiceProvider>&    serviceProvider,
                   const skr::Arc<WindowOptions>&           options,
                   const skr::Arc<skr::Logger<IBLService>>& logger);

        ~IBLService();

        IBLService(const IBLService&)            = delete;
        IBLService& operator=(const IBLService&) = delete;

        /// Specular prefiltered environment: cube map, one mip per roughness
        /// step (mip 0 is the sharp environment).
        skr::Arc<Image> GetEnvironmentMap() const { return mEnvironment; }
        skr::Arc<Image> GetIrradianceMap() const { return mIrradiance; }
        skr::Arc<Image> GetBrdfLut() const { return mBrdfLut; }
        /// std140 `vec4[9]` order-2 SH of the irradiance map (diffuse IBL).
        skr::Arc<Buffer> GetIrradianceShBuffer() const { return mIrradianceSh; }
        skr::Arc<Image>  GetLtcMatrixMap() const { return mLtcMatrix; }
        skr::Arc<Image>  GetLtcAmplMap() const { return mLtcAmpl; }

        vk::Sampler GetEnvironmentSampler() const
        {
            return mEnvironmentSampler;
        }
        vk::Sampler GetIrradianceSampler() const { return mIrradianceSampler; }
        vk::Sampler GetBrdfSampler() const { return mBrdfSampler; }
        vk::Sampler GetLtcSampler() const { return mLtcSampler; }

        float         GetIntensity() const { return mIntensity; }
        void          SetIntensity(float intensity) { mIntensity = intensity; }
        std::uint32_t GetEnvironmentMipCount() const
        {
            return mEnvironment ? mEnvironment->GetMipLevels() : 1;
        }

        bool IsReady() const
        {
            return mEnvironment && mIrradiance && mIrradianceSh && mBrdfLut &&
                   mLtcMatrix && mLtcAmpl;
        }

        /// The window was closed; no more images will be built.
        void ReleaseServiceProvider() { mServiceProvider = nullptr; }

      private:
        void createSamplers();
        void buildEnvironment(const WindowOptions& options);
        /// The procedural sky as drawn, without the sun disk: the sun is a
        /// light of its own.
        void generateSkyGradient(const WindowOptions& options,
                                 std::vector<float>& out, int width,
                                 int height) const;
        void generateProceduralSky(std::vector<float>& out, int width,
                                   int height) const;
        bool loadHdrFile(const std::string& path, std::vector<float>& out,
                         int& width, int& height) const;
        void downsampleEquirect(std::vector<float>& data, int& width,
                                int& height, int maxWidth) const;
        void generateBrdfLut(std::vector<float>& out, int size) const;
        skr::Arc<Image> uploadFloatRgb(const std::vector<float>& rgba,
                                       int width, int height,
                                       bool generateMips) const;

        skr::Arc<Device>                  mDevice;
        skr::Arc<skr::ServiceProvider>    mServiceProvider;
        skr::Arc<skr::Logger<IBLService>> mLogger;
        float                             mIntensity = 1.0f;

        skr::Arc<Image>  mEnvironment;
        skr::Arc<Image>  mIrradiance;
        skr::Arc<Buffer> mIrradianceSh;
        skr::Arc<Image>  mBrdfLut;
        skr::Arc<Image>  mLtcMatrix;
        skr::Arc<Image>  mLtcAmpl;

        vk::Sampler mEnvironmentSampler = nullptr;
        vk::Sampler mIrradianceSampler  = nullptr;
        vk::Sampler mBrdfSampler        = nullptr;
        vk::Sampler mLtcSampler         = nullptr;
    };

} // namespace FREYA_NAMESPACE
