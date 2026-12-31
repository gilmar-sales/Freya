#pragma once

#include "Freya/Export.hpp"

#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Fluent builder for WindowOptions configuration.
     *
     * Provides chainable methods for all WindowOptions fields.
     */
    class FRA_API WindowOptionsBuilder
    {
      public:
        /**
         * @brief Constructs builder with default options.
         */
        WindowOptionsBuilder();
        ~WindowOptionsBuilder() = default;

        /**
         * @brief Sets window title.
         * @param title Window title string
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetTitle(const std::string& title);

        /**
         * @brief Sets window width.
         * @param width Width in pixels
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetWidth(std::uint32_t width);

        /**
         * @brief Sets window height.
         * @param height Height in pixels
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetHeight(std::uint32_t height);

        /**
         * @brief Sets window presentation flags (VSync / Fullscreen).
         * @param flags WindowFlags bitmask
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetWindowFlags(WindowFlags flags);

        /**
         * @brief Sets vertical synchronization.
         * @param enabled true to enable vsync
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetVSync(bool enabled);

        /**
         * @brief Sets fullscreen mode.
         * @param enabled true for fullscreen
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetFullscreen(bool enabled);

        /**
         * @brief Opens the window without a title bar or frame.
         * @param enabled true for a borderless window
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetBorderless(bool enabled);

        /// Opens the window maximized.
        WindowOptionsBuilder& SetMaximized(bool enabled);

        /// Creates the window invisible; reveal it with Window::Show.
        WindowOptionsBuilder& SetHidden(bool enabled);

        /// Whether the user can resize the window (default true).
        WindowOptionsBuilder& SetResizable(bool enabled);

        /// Whether the drawable uses the display's real pixels (default true).
        WindowOptionsBuilder& SetHighPixelDensity(bool enabled);

        /**
         * @brief Sets the frames in flight (default 2).
         * @param frameCount Frames the CPU may record ahead of the GPU
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetFrameCount(std::uint32_t frameCount);

        /**
         * @brief Sets the swapchain images asked for (default 3), clamped to
         * what the surface supports.
         */
        WindowOptionsBuilder& SetImageCount(std::uint32_t imageCount);

        /**
         * @brief Sets clear color for render pass.
         *
         * In a window it is the color of the sky (pixels without geometry),
         * as a display color; alpha is ignored there. Model previews use it
         * as their default background, alpha included.
         * @param clearColor Clear color value
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetClearColor(const Vec4& clearColor);

        /**
         * @brief Sets draw distance for frustum culling.
         * @param drawDistance Draw distance in world units
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetDrawDistance(float drawDistance);

        /**
         * @brief Sets maximum number of lights.
         * @param maxLights Maximum light count (default 1024, clamped to
         * kMaxLights)
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetMaxLights(std::uint32_t maxLights);

        WindowOptionsBuilder& SetIblIntensity(float intensity);

        WindowOptionsBuilder& SetExposure(float exposure);

        /// Relative (default) or Physical lighting units for this window.
        WindowOptionsBuilder& SetLightUnits(LightUnits units);

        /// Exposure of a Physical window (see Ev100FromCamera).
        WindowOptionsBuilder& SetEv100(float ev100);

        /// Illuminance where automatic light ranges end (Physical windows).
        WindowOptionsBuilder& SetLightCutoffLux(float lux);

        /// Lux the .hdr environment lights a Physical window with.
        WindowOptionsBuilder& SetEnvironmentIlluminance(float lux);

        /// Range of auto exposure in a Physical window.
        WindowOptionsBuilder& SetAutoExposureEv100Range(float minEv100,
                                                        float maxEv100);

        /**
         * @brief Enables or disables RenderFlags::AutoExposure.
         */
        WindowOptionsBuilder& SetAutoExposure(bool enable);

        /**
         * @brief Sets the histogram luminance range in log2 units (EV). The
         * same range clamps the exposure adjustment.
         */
        WindowOptionsBuilder& SetAutoExposureRange(float minEv, float maxEv);

        /**
         * @brief Sets the adaptation speeds (1/s) toward brighter / darker
         * exposure targets.
         */
        WindowOptionsBuilder& SetAutoExposureSpeeds(float speedUp,
                                                    float speedDown);

        /**
         * @brief Sets the extra EV added to the metered exposure.
         */
        WindowOptionsBuilder& SetAutoExposureCompensation(float ev);

        /// Fog parameters. Use SetEnableFog to turn the effect on.
        WindowOptionsBuilder& SetFogSettings(const FogSettings& fog);

        WindowOptionsBuilder& SetAmbient(const Vec3& color, float intensity);

        WindowOptionsBuilder& SetEnvironmentMapPath(const std::string& path);

        /// Sky behind geometry in the window. Clear keeps clearColor.
        WindowOptionsBuilder& SetTonemapper(Tonemapper tonemapper);
        WindowOptionsBuilder& SetSkyMode(SkyMode mode);
        /// Procedural gradient colours: zenith, horizon and ground.
        WindowOptionsBuilder& SetSkyColors(
            const Vec3& zenith, const Vec3& horizon, const Vec3& ground);
        /// Sun direction (+Y up, normalised on use) and glow intensity (0 = no
        /// sun).
        WindowOptionsBuilder& SetSkySun(const Vec3& direction, float intensity);
        WindowOptionsBuilder& SetSkyIntensity(float intensity);

        WindowOptionsBuilder& SetShadowMinVisibility(float minVisibility);

        /**
         * @brief Apply a shadow preset or disable shadow rendering.
         */
        WindowOptionsBuilder& SetShadowQuality(ShadowQuality quality);
        /// Override the preset without toggling shadows.
        WindowOptionsBuilder& SetVsmSettings(VsmSettings settings);

        WindowOptionsBuilder& SetSsaoQuality(SsaoQuality quality);

        WindowOptionsBuilder& SetBloomQuality(BloomQuality quality);

        /**
         * @brief Applies an AnimationQuality preset (LOD distances /
         * Hz rates / bakeHz). Per-field setters still override after.
         */
        WindowOptionsBuilder& SetAnimationQuality(AnimationQuality quality);

        WindowOptionsBuilder& SetAnimFlags(AnimFlags flags);

        WindowOptionsBuilder& SetAnimLodEnabled(bool enabled);

        WindowOptionsBuilder& SetAnimBakeHz(float hz);

        WindowOptionsBuilder& SetQuantizeGpuAnimJoints(bool enabled);

        /**
         * @brief Number of GPU clip header slots (1..4096, default 32).
         * Invalid values are rejected when the renderer builds its GPU anim
         * pass.
         */
        WindowOptionsBuilder& SetGpuAnimClipCapacity(std::uint32_t clips);

        /**
         * @brief Skeletons resident at once in the GPU anim atlas
         * (1..4096, default 1024). Invalid values are rejected when the
         * renderer builds its GPU anim pass.
         */
        WindowOptionsBuilder& SetGpuAnimSkeletonCapacity(
            std::uint32_t skeletons);

        /**
         * @brief Bytes of the shared GPU joint sample pool (default 3 MiB).
         * Rounded down to whole samples for the active joint format.
         */
        WindowOptionsBuilder& SetGpuAnimBakeBytes(std::uint64_t bytes);

        WindowOptionsBuilder& SetRenderFlags(RenderFlags flags);

        WindowOptionsBuilder& SetSsaoResolutionDivisor(std::uint32_t divisor);

        WindowOptionsBuilder& SetSsaoRadius(float radius);

        WindowOptionsBuilder& SetSsaoBias(float bias);

        WindowOptionsBuilder& SetSsaoPower(float power);

        WindowOptionsBuilder& SetDeferredDebugView(DeferredDebugView view);

        WindowOptionsBuilder& SetSsaoIntensity(float intensity);

        WindowOptionsBuilder& SetBloomResolutionDivisor(std::uint32_t divisor);

        WindowOptionsBuilder& SetBloomThreshold(float threshold);

        WindowOptionsBuilder& SetBloomExtractScale(float scale);

        WindowOptionsBuilder& SetBloomScatter(float scatter);

        WindowOptionsBuilder& SetBloomStrength(float strength);

        WindowOptionsBuilder& SetMotionBlurShutter(float shutter);
        WindowOptionsBuilder& SetMotionBlurMaxPixels(float pixels);

        /// Selects the temporal upscaler (UpscalerKind::None disables it).
        WindowOptionsBuilder& SetUpscaler(UpscalerKind kind);

        /// Render scale preset of the upscaler (see UpscalerQuality).
        WindowOptionsBuilder& SetUpscalerQuality(UpscalerQuality quality);

        /// Sharpening of the upscaler output, 0 (off) to 1 (strongest).
        WindowOptionsBuilder& SetSharpness(float sharpness);

        WindowOptionsBuilder& WithReverseZ(bool value = true);

        /**
         * @brief Sets depth buffer precision (Standard = D24 default).
         * @param precision Low (D16), Standard (D24) or High (D32F)
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetDepthPrecision(DepthPrecision precision);

        /**
         * @brief Enables 32-bit float depth when true, D24 default when
         * false. Convenience wrapper over SetDepthPrecision.
         * @param enabled true for High precision
         * @return Reference to this for chaining
         */
        WindowOptionsBuilder& SetHighPrecisionDepth(bool enabled = true);

        WindowOptionsBuilder& SetEnableShadows(bool enable);

        WindowOptionsBuilder& SetEnableSsao(bool enable);

        WindowOptionsBuilder& SetEnableBloom(bool enable);
        WindowOptionsBuilder& SetEnableMotionBlur(bool enable);
        WindowOptionsBuilder& SetEnableFog(bool enable);

        /// Froxel volumetric fog. Use SetEnableVolumetricFog to turn it on.
        WindowOptionsBuilder& SetVolumetricFogSettings(
            const VolumetricFogSettings& settings);
        WindowOptionsBuilder& SetEnableVolumetricFog(bool enable);

        /// Screen-space reflections. Use SetEnableSsr to turn them on.
        WindowOptionsBuilder& SetSsrSettings(const SsrSettings& settings);
        WindowOptionsBuilder& SetEnableSsr(bool enable);

        WindowOptionsBuilder& SetEnableFxaa(bool enable);

        /// Lower = pick coarser mesh LODs sooner (screen diameter in px).
        WindowOptionsBuilder& SetMeshLodPixelRef(float pixels);

        /// Diameter shrink per LOD step (> 1). Lower = denser LOD ladder.
        WindowOptionsBuilder& SetMeshLodStep(float step);

        /// Mip bias of material textures, -4 to 4 (see
        /// WindowOptions::textureMipBias).
        WindowOptionsBuilder& SetTextureMipBias(float bias);

        /**
         * @brief Builds and returns the WindowOptions object.
         * @return Shared pointer to configured WindowOptions
         */
        skr::Arc<WindowOptions> Build();

      protected:
        const skr::Arc<WindowOptions>& GetWindowOptions() const
        {
            return mWindowOptions;
        }

      private:
        skr::Arc<WindowOptions>
            mWindowOptions; ///< WindowOptions instance being built
    };

} // namespace FREYA_NAMESPACE
