#pragma once

#include "Freya/FreyaOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Fluent builder for FreyaOptions configuration.
     *
     * Provides chainable methods for all FreyaOptions fields.
     */
    class FreyaOptionsBuilder
    {
      public:
        /**
         * @brief Constructs builder with default options.
         */
        FreyaOptionsBuilder();
        ~FreyaOptionsBuilder() = default;

        /**
         * @brief Sets window title.
         * @param title Window title string
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetTitle(const std::string& title);

        /**
         * @brief Sets window width.
         * @param width Width in pixels
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetWidth(std::uint32_t width);

        /**
         * @brief Sets window height.
         * @param height Height in pixels
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetHeight(std::uint32_t height);

        /**
         * @brief Sets window presentation flags (VSync / Fullscreen).
         * @param flags WindowFlags bitmask
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetWindowFlags(WindowFlags flags);

        /**
         * @brief Sets vertical synchronization.
         * @param enabled true to enable vsync
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetVSync(bool enabled);

        /**
         * @brief Sets fullscreen mode.
         * @param enabled true for fullscreen
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetFullscreen(bool enabled);

        /**
         * @brief Opens the window without a title bar or frame.
         * @param enabled true for a borderless window
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetBorderless(bool enabled);

        /**
         * @brief Sets frame count (swapchain image count).
         * @param frameCount Number of frames
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetFrameCount(std::uint32_t frameCount);

        /**
         * @brief Sets clear color for render pass.
         * @param clearColor Clear color value
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetClearColor(const glm::vec4& clearColor);

        /**
         * @brief Sets draw distance for frustum culling.
         * @param drawDistance Draw distance in world units
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetDrawDistance(float drawDistance);

        /**
         * @brief Sets maximum number of lights.
         * @param maxLights Maximum light count (default 1024, clamped to
         * kMaxLights)
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetMaxLights(std::uint32_t maxLights);

        FreyaOptionsBuilder& SetIblIntensity(float intensity);

        FreyaOptionsBuilder& SetExposure(float exposure);

        /**
         * @brief Enables or disables RenderFlags::AutoExposure.
         */
        FreyaOptionsBuilder& SetAutoExposure(bool enable);

        /**
         * @brief Sets the histogram luminance range in log2 units (EV). The
         * same range clamps the exposure adjustment.
         */
        FreyaOptionsBuilder& SetAutoExposureRange(float minEv, float maxEv);

        /**
         * @brief Sets the adaptation speeds (1/s) toward brighter / darker
         * exposure targets.
         */
        FreyaOptionsBuilder& SetAutoExposureSpeeds(float speedUp,
                                                   float speedDown);

        /**
         * @brief Sets the extra EV added to the metered exposure.
         */
        FreyaOptionsBuilder& SetAutoExposureCompensation(float ev);

        /// Fog parameters. Use SetEnableFog to turn the effect on.
        FreyaOptionsBuilder& SetFogSettings(const FogSettings& fog);

        FreyaOptionsBuilder& SetAmbient(const glm::vec3& color,
                                        float            intensity);

        FreyaOptionsBuilder& SetEnvironmentMapPath(const std::string& path);

        FreyaOptionsBuilder& SetShadowMinVisibility(float minVisibility);

        /**
         * @brief Enables or disables shadows and records the quality level
         * reported by Renderer::GetShadowQuality. Off clears
         * RenderFlags::Shadows.
         */
        FreyaOptionsBuilder& SetShadowQuality(ShadowQuality quality);

        FreyaOptionsBuilder& SetSsaoQuality(SsaoQuality quality);

        FreyaOptionsBuilder& SetBloomQuality(BloomQuality quality);

        /**
         * @brief Applies an AnimationQuality preset (LOD distances /
         * Hz rates / bakeHz). Per-field setters still override after.
         */
        FreyaOptionsBuilder& SetAnimationQuality(AnimationQuality quality);

        FreyaOptionsBuilder& SetAnimFlags(AnimFlags flags);

        FreyaOptionsBuilder& SetAnimLodEnabled(bool enabled);

        FreyaOptionsBuilder& SetAnimBakeHz(float hz);

        FreyaOptionsBuilder& SetQuantizeGpuAnimJoints(bool enabled);

        /**
         * @brief Number of GPU clip header slots (1..4096, default 32).
         * Invalid values are rejected when the renderer builds its GPU anim
         * pass.
         */
        FreyaOptionsBuilder& SetGpuAnimClipCapacity(std::uint32_t clips);

        /**
         * @brief Bytes of the shared GPU joint sample pool (default 3 MiB).
         * Rounded down to whole samples for the active joint format.
         */
        FreyaOptionsBuilder& SetGpuAnimBakeBytes(std::uint64_t bytes);

        FreyaOptionsBuilder& SetRenderFlags(RenderFlags flags);

        FreyaOptionsBuilder& SetSsaoResolutionDivisor(std::uint32_t divisor);

        FreyaOptionsBuilder& SetSsaoRadius(float radius);

        FreyaOptionsBuilder& SetSsaoBias(float bias);

        FreyaOptionsBuilder& SetSsaoPower(float power);

        FreyaOptionsBuilder& SetDeferredDebugView(DeferredDebugView view);

        FreyaOptionsBuilder& SetSsaoIntensity(float intensity);

        FreyaOptionsBuilder& SetBloomResolutionDivisor(std::uint32_t divisor);

        FreyaOptionsBuilder& SetBloomThreshold(float threshold);

        FreyaOptionsBuilder& SetBloomExtractScale(float scale);

        FreyaOptionsBuilder& SetBloomStrength(float strength);

        FreyaOptionsBuilder& SetMotionBlurShutter(float shutter);
        FreyaOptionsBuilder& SetMotionBlurMaxPixels(float pixels);

        /// Selects the temporal upscaler (UpscalerKind::None disables it).
        FreyaOptionsBuilder& SetUpscaler(UpscalerKind kind);

        /// Render scale preset of the upscaler (see UpscalerQuality).
        FreyaOptionsBuilder& SetUpscalerQuality(UpscalerQuality quality);

        /// Sharpening of the upscaler output, 0 (off) to 1 (strongest).
        FreyaOptionsBuilder& SetSharpness(float sharpness);

        FreyaOptionsBuilder& WithReverseZ(bool value = true);

        /**
         * @brief Sets depth buffer precision (Standard = D24 default).
         * @param precision Low (D16), Standard (D24) or High (D32F)
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetDepthPrecision(DepthPrecision precision);

        /**
         * @brief Enables 32-bit float depth when true, D24 default when
         * false. Convenience wrapper over SetDepthPrecision.
         * @param enabled true for High precision
         * @return Reference to this for chaining
         */
        FreyaOptionsBuilder& SetHighPrecisionDepth(bool enabled = true);

        FreyaOptionsBuilder& SetShaderRoot(const std::string& shaderRoot);

        /**
         * @brief GLSL source tree compiled at runtime in place of the
         * matching `.spv` under the shader root (see
         * FreyaOptions::shaderSourceRoot).
         */
        FreyaOptionsBuilder& SetShaderSourceRoot(
            const std::string& shaderSourceRoot);

        /**
         * @brief Rebuild pipelines when a loaded shader file changes
         * (see FreyaOptions::shaderHotReload).
         */
        FreyaOptionsBuilder& SetShaderHotReload(bool enabled = true);

        /// Seeds the pipeline cache with a blob from SavePipelineCache().
        FreyaOptionsBuilder& SetPipelineCacheData(
            std::span<const std::byte> data);

        /// Seeds the pipeline cache from a binary file (see
        /// FreyaOptions::pipelineCachePath).
        FreyaOptionsBuilder& SetPipelineCachePath(const std::string& path);

        /// Debug: simulate device loss after @p frame frames (0 disables).
        FreyaOptionsBuilder& SetDebugForceDeviceLostFrame(std::uint32_t frame);

        FreyaOptionsBuilder& SetEnableShadows(bool enable);

        FreyaOptionsBuilder& SetEnableSsao(bool enable);

        FreyaOptionsBuilder& SetEnableBloom(bool enable);
        FreyaOptionsBuilder& SetEnableMotionBlur(bool enable);
        FreyaOptionsBuilder& SetEnableFog(bool enable);

        /// Froxel volumetric fog. Use SetEnableVolumetricFog to turn it on.
        FreyaOptionsBuilder& SetVolumetricFogSettings(
            const VolumetricFogSettings& settings);
        FreyaOptionsBuilder& SetEnableVolumetricFog(bool enable);

        /// Screen-space reflections. Use SetEnableSsr to turn them on.
        FreyaOptionsBuilder& SetSsrSettings(const SsrSettings& settings);
        FreyaOptionsBuilder& SetEnableSsr(bool enable);

        FreyaOptionsBuilder& SetEnableFxaa(bool enable);

        /// Lower = pick coarser mesh LODs sooner (screen diameter in px).
        FreyaOptionsBuilder& SetMeshLodPixelRef(float pixels);

        /// Diameter shrink per LOD step (> 1). Lower = denser LOD ladder.
        FreyaOptionsBuilder& SetMeshLodStep(float step);

        /**
         * @brief Builds and returns the FreyaOptions object.
         * @return Shared pointer to configured FreyaOptions
         */
        skr::Arc<FreyaOptions> Build();

      private:
        skr::Arc<FreyaOptions>
            mFreyaOptions; ///< FreyaOptions instance being built
    };

} // namespace FREYA_NAMESPACE
