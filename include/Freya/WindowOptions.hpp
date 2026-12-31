#pragma once

#include "Freya/Core/Photometry.hpp"
#include "Freya/Export.hpp"

#include "Freya/Config.hpp"
#include "Freya/Core/Flags.hpp"
#include "Freya/Core/ReflectionProbe.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Shadow quality level, set via
     * WindowOptionsBuilder::SetShadowQuality.
     *
     * Active presets replace the VSM settings. Off preserves them.
     */
    enum class ShadowQuality
    {
        Low,
        Medium,
        High,
        Ultra,
        Off ///< skip shadow maps; lighting ignores castShadows
    };

    enum class VsmFilter : std::uint32_t
    {
        Hard,
        Pcf2x2,
        Pcf4x4
    };

    struct VsmSettings
    {
        std::uint32_t physicalPages   = 2048;
        float         resolutionScale = 1.f;
        float         localTexelScale = 2.f;
        std::uint32_t maxLocalViews   = 64;
        VsmFilter     filter          = VsmFilter::Pcf4x4;

        bool operator==(const VsmSettings&) const = default;
    };

    [[nodiscard]] constexpr VsmSettings ShadowSettingsFor(ShadowQuality quality)
    {
        switch (quality)
        {
            case ShadowQuality::Low:
                return { 512, 2.f, 2.f, 6, VsmFilter::Hard };
            case ShadowQuality::Medium:
                return { 1024, 1.5f, 2.f, 24, VsmFilter::Pcf2x2 };
            case ShadowQuality::Ultra:
                return { 4096, .75f, 1.5f, 64, VsmFilter::Pcf4x4 };
            case ShadowQuality::Off:
                return { 0, 1.f, 2.f, 0, VsmFilter::Hard };
            case ShadowQuality::High:
                return {};
        }
        return {};
    }

    /// Most recent completed GPU sample for this window.
    struct VsmStats
    {
        bool          valid                = false;
        std::uint32_t physicalPages        = 0;
        std::uint32_t freePages            = 0;
        std::uint32_t requestedAllocations = 0;
        std::uint32_t failedAllocations    = 0;
        std::uint32_t dirtyPages           = 0;
        std::uint32_t requestedDraws       = 0;
        std::uint32_t emittedDraws         = 0;
        std::uint32_t activeLocalViews     = 0;
        float         lodBias              = 0.f;
    };

    /**
     * @brief SSAO cost / fidelity preset (resolution scale + AO knobs).
     */
    enum class SsaoQuality
    {
        Low,    ///< half-res, softer / cheaper knobs
        Medium, ///< half-res (default look)
        High,   ///< half-res, stronger occlusion
        Ultra,  ///< full-res, strongest
        Off     ///< lighting uses white AO fallback
    };

    /**
     * @brief Deferred lighting debug visualization (G-buffer / SSAO / shadows).
     *
     * None keeps the lit path. Any other value replaces lighting output with
     * a debug visualization and disables ACES tonemap in composite.
     * Values match the lighting.frag push-constant debugMode.
     */
    enum class DeferredDebugView : std::uint32_t
    {
        None        = 0,
        Albedo      = 1,
        Normal      = 2,
        Depth       = 3,
        Roughness   = 4,
        Metalness   = 5,
        MaterialAO  = 6,
        MaterialId  = 7,
        Velocity    = 8,
        SsaoBlurred = 9,
        SsaoRaw     = 10,
        Shadows     = 11,
        /// Authored emissive radiance.
        Emissive = 12,
        /// Screen-space reflection term alone: the scene is replaced by the
        /// SSR output, so everything but reflections is black. Shows the
        /// change SSR makes to the IBL specular, so negative parts are clamped
        /// to black. Forces the SSR pass on for this frame.
        SsrRaw = 13,
    };

    [[nodiscard]] FRA_API bool IsDeferredDebugActive(DeferredDebugView view);

    /// True when the view reads shadow data (VSM render + light tiles):
    /// the lit path and the Shadows view. Other debug views skip it.
    [[nodiscard]] FRA_API bool DebugViewNeedsShadowData(DeferredDebugView view);

    /// True when the view reads SSAO: the lit path and the SSAO views.
    [[nodiscard]] FRA_API bool DebugViewNeedsSsao(DeferredDebugView view);

    /**
     * @brief Bloom pyramid preset. Preserves the artistic controls.
     */
    enum class BloomQuality
    {
        Low,    ///< quarter-res, 4 levels
        Medium, ///< half-res, 5 levels (default)
        High,   ///< half-res, 6 levels
        Ultra,  ///< full-res, 6 levels
        Off     ///< black fallback texture
    };

    /**
     * @brief Curve that brings the HDR scene into the display range.
     */
    enum class Tonemapper : std::uint32_t
    {
        Aces = 0,       ///< filmic ACES fit (Narkowicz): contrasty, default
        AgX,            ///< soft roll-off, keeps hues in bright colors
        KhronosNeutral, ///< Khronos PBR Neutral: base colors stay true
    };

    /**
     * @brief Temporal upscaler that renders below the output resolution.
     *
     * None renders at the output resolution. A backend that is not built in
     * (or not supported by the device) falls back to None.
     */
    enum class UpscalerKind : std::uint32_t
    {
        None = 0, ///< native resolution, no upscaling
        Fsr3,     ///< AMD FidelityFX Super Resolution 3.1 (Vulkan)
        Xess,     ///< Intel XeSS super resolution (Vulkan). Needs
                  ///< FREYA_XESS_SDK_DIR
    };

    /**
     * @brief Render scale preset of the temporal upscaler.
     *
     * The scene renders at output / scale per axis. Ignored when the upscaler
     * is None. Factors follow the FSR 3.1 integration guide.
     */
    enum class UpscalerQuality : std::uint32_t
    {
        NativeAA,         ///< 1.0x: anti-aliasing only, no scaling
        UltraQualityPlus, ///< 1.3x (XeSS only; FSR uses 1.3x too)
        UltraQuality,     ///< 1.5x (XeSS 1.3+; FSR uses 1.5x)
        Quality,          ///< 1.5x FSR, 1.7x XeSS 1.3+
        Balanced,         ///< 1.7x FSR, 2.0x XeSS 1.3+
        Performance,      ///< 2.0x FSR, 2.3x XeSS 1.3+
        UltraPerformance, ///< 3.0x
    };

    /**
     * @brief Animation rate LOD preset (crowd / many skinned actors).
     *
     * Controls distance bands and per-tier pose update rates in Hz
     * (wall-clock), independent of display FPS. Playback never freezes:
     * skipped frames keep the last skin palette. Applied via
     * WindowOptionsBuilder::SetAnimationQuality.
     */
    enum class AnimationQuality
    {
        Low,    ///< short Near band, lower Far Hz
        Medium, ///< balanced 4-tier bands
        High,   ///< wider Near / Mid (default)
        Ultra,  ///< all actors skin every display frame
        Off     ///< disable rate LOD (same as Ultra for cost)
    };

    /**
     * @brief Depth buffer precision preset.
     *
     * Standard is the vendor-recommended default (24-bit depth). Low prefers
     * 16-bit depth for memory / bandwidth savings where precision allows. High
     * opts into 32-bit float depth for large view distances / ReverseZ setups
     * that need the extra precision.
     */
    enum class DepthPrecision
    {
        Low,      ///< D16_UNORM preferred (cheapest)
        Standard, ///< D24_UNORM_S8_UINT preferred (default)
        High,     ///< D32_SFLOAT preferred (extra precision)
    };

    /**
     * @brief What the window shows where no geometry was drawn.
     */
    enum class SkyMode : std::uint32_t
    {
        Clear,      ///< Flat WindowOptions::clearColor (default)
        Procedural, ///< Gradient and sun from the WindowOptions sky fields
    };

    /**
     * @brief Window presentation flags (PascalCase bitmask).
     */
    enum class WindowFlags : std::uint32_t
    {
        None       = 0,
        VSync      = 1u,
        Fullscreen = 2u,
        /// No title bar or frame (splash screens). Toggle at runtime with
        /// Window::SetBorderless.
        Borderless = 4u,
        /// Starts maximized. Read at window creation.
        Maximized = 8u,
        /// Created invisible; Window::Show reveals it. Read at creation.
        Hidden = 16u,
        /// The user cannot resize the window. Read at creation.
        NotResizable = 32u,
        /// One pixel per window unit on scaled displays, upscaled by the OS.
        /// Read at creation.
        LowPixelDensity = 64u
    };

    /**
     * @brief Render pipeline feature flags (PascalCase bitmask).
     */
    enum class RenderFlags : std::uint32_t
    {
        None     = 0,
        Shadows  = 1u,
        Ssao     = 2u,
        Bloom    = 8u,
        ReverseZ = 32u,
        Fxaa     = 64u,
        /// Per-pixel motion blur on the opaque scene, driven by the G-buffer
        /// velocity (tune with motionBlurShutter / motionBlurMaxPixels). Off by
        /// default.
        MotionBlur = 128u,
        /// Automatic exposure: a luminance histogram of the scene adapts a
        /// relative multiplier over time (see autoExposure* options). Off by
        /// default; with it off the output is unchanged.
        AutoExposure = 256u,
        /// Analytic exponential height fog applied to lit and translucent
        /// surfaces (not the sky). Tune with FogSettings. Off by default; with
        /// it off the output is unchanged.
        Fog = 512u,
        /// Froxel volumetric fog: a 3D grid of in-scattering and transmittance
        /// that adds light shafts from the sun (shadowed by the virtual shadow
        /// maps). Tune with VolumetricFogSettings. Off by default.
        VolumetricFog = 1024u,
        /// Screen-space reflections replacing the IBL specular where a ray
        /// hits visible geometry (tune with SsrSettings). Off by default; with
        /// it off the output is unchanged.
        Ssr = 2048u
    };

    /**
     * @brief GPU animation feature flags (PascalCase bitmask).
     */
    enum class AnimFlags : std::uint32_t
    {
        None           = 0,
        Lod            = 1u,
        QuantizeJoints = 2u
    };

    /**
     * @brief Pixel extent used by WindowOptions helpers (Vulkan-free).
     */
    struct Extent2D
    {
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
    };

    /**
     * @brief Scales a full render extent by an integer divisor (≥1).
     */
    FRA_API Extent2D ScaledExtent(Extent2D full, std::uint32_t divisor);

    /**
     * @brief Analytic exponential height fog (RenderFlags::Fog).
     *
     * Extinction follows density(y) = density * exp(-heightFalloff *
     * (y - baseHeight)) and is integrated in closed form along each view ray.
     * Fog starts at distanceStart; the first directional lights add forward
     * in-scatter weighted by sunInScatter.
     */
    struct FogSettings
    {
        /// Extinction per world unit at baseHeight.
        float density = 0.02f;
        /// How fast density falls off with height (per world unit). 0 gives
        /// uniform fog.
        float heightFalloff = 0.1f;
        /// Height at which density equals `density`.
        float baseHeight = 0.0f;
        /// View distance before fog begins to accumulate.
        float distanceStart = 0.0f;
        /// Multiplier on directional-light forward scattering (0 disables it).
        float sunInScatter = 0.25f;
        /// Linear RGB of the ambient in-scatter.
        Vec3 color = Vec3(0.62f, 0.70f, 0.80f);
        /// Sky fade: between these view distances geometry dissolves into the
        /// sky behind it (clear color or procedural sky), so far silhouettes
        /// disappear. Window path only. Off while skyFadeEnd <= skyFadeStart.
        float skyFadeStart = 0.0f;
        /// Distance from which only the sky is visible. Keep it below
        /// drawDistance to hide the far clip.
        float skyFadeEnd = 0.0f;
    };

    /**
     * @brief Froxel volumetric fog (RenderFlags::VolumetricFog).
     *
     * The medium has extinction density(y) = density * exp(-heightFalloff *
     * (y - baseHeight)). Each froxel scatters the sun (through the shadow
     * maps) and ambient light. Slices span [near, maxDistance] along view
     * depth, exponentially spaced.
     */
    struct VolumetricFogSettings
    {
        /// Extinction per world unit at baseHeight.
        float density       = 0.03f;
        float heightFalloff = 0.1f;
        float baseHeight    = 0.0f;
        /// Far slice boundary: the medium beyond it is not integrated.
        float maxDistance = 120.0f;
        /// Henyey-Greenstein g for the sun's forward scattering.
        float anisotropy = 0.6f;
        /// Multiplier on directional-light in-scattering.
        float sunStrength = 1.0f;
        /// Multiplier on the ambient in-scattering (uses `ambientColor`).
        float ambientStrength = 0.15f;
        Vec3  ambientColor    = Vec3(0.62f, 0.70f, 0.80f);
    };

    /**
     * @brief Screen-space reflections (RenderFlags::Ssr).
     *
     * Rays are marched on the depth buffer. A hit replaces the IBL specular of
     * the pixel, which stays where the ray misses. Rougher surfaces fade out
     * towards maxRoughness, where the IBL alone is used.
     */
    struct SsrSettings
    {
        /// Surfaces rougher than this keep the IBL reflection only.
        float maxRoughness = 0.4f;
        /// World-space length of the ray. Hits beyond it are not found.
        float maxDistance = 40.0f;
        /// Depth samples along the ray. More steps find thinner geometry.
        std::uint32_t maxSteps = 48;
        /// How far behind a surface, in world units, a hit still counts.
        float thickness = 0.5f;
        /// Multiplier on the reflection strength (1 = physical).
        float intensity = 1.0f;
        /// Trace at half the render resolution and bilinearly upsample.
        bool halfRes = true;
    };

    /**
     * @brief Global configuration options for Freya engine.
     */
    struct WindowOptions
    {
        std::string   title     = "Freya Window";
        std::uint32_t width     = 800;
        std::uint32_t height    = 600;
        WindowFlags windowFlags = WindowFlags::VSync | WindowFlags::Fullscreen;
        /// Frames the CPU may record ahead of the GPU: every per-frame
        /// resource is duplicated this many times.
        std::uint32_t frameCount = 2;
        /// Swapchain images asked for, clamped to what the surface supports.
        std::uint32_t imageCount   = 3;
        Vec4          clearColor   = { 0.0f, 0.0f, 0.0f, 0.0f };
        float         drawDistance = 1000.0f;
        std::uint32_t maxLights    = 1024;
        float         iblIntensity = 0.7f;
        float         exposure     = 0.7f;
        /// Physical windows ignore `exposure` and iblIntensity: see ev100.
        LightUnits lightUnits = LightUnits::Relative;
        /// Exposure of a Physical window, and where auto exposure starts.
        /// About 15 for a sunny day, 7 for a lit room.
        float ev100 = 15.0f;
        /// Physical windows: a point or spot light without an explicit range
        /// ends where its illuminance drops below this.
        float lightCutoffLux = 0.1f;
        /// Physical windows: scales the .hdr environment so a surface facing up
        /// receives this much from it. Unset, the map is read as nits. The
        /// procedural sky is authored in nits and is not scaled.
        std::optional<float> environmentIlluminance;
        Tonemapper           tonemapper = Tonemapper::Aces;

        // --- Auto exposure (RenderFlags::AutoExposure) ---
        /// Log2 luminance range of the histogram; also clamps the exposure
        /// adjustment in EV.
        float autoExposureMinEv = -8.0f;
        float autoExposureMaxEv = 4.0f;
        /// Adaptation speed (1/s) toward a brighter / darker target.
        float autoExposureSpeedUp   = 2.0f;
        float autoExposureSpeedDown = 1.0f;
        /// Extra EV on top of the metered exposure. Adjustable at runtime
        /// with LightService::SetAutoExposureCompensation.
        float autoExposureCompensationEv = 0.0f;
        /// Physical windows meter and clamp in EV100 instead of the range
        /// above. Night sky to snow under the sun.
        float autoExposureMinEv100 = -4.0f;
        float autoExposureMaxEv100 = 18.0f;

        /// Fog parameters (RenderFlags::Fog). Adjustable at runtime with
        /// LightService::SetFogSettings.
        FogSettings fog;

        /// Froxel volumetric fog parameters (RenderFlags::VolumetricFog).
        VolumetricFogSettings volumetricFog;

        /// Screen-space reflection parameters (RenderFlags::Ssr).
        SsrSettings ssr;

        std::string environmentMapPath =
            "./Resources/Environments/studio_small_09_4k.hdr";
        /// Local reflection probes by slot (Renderer::SetReflectionProbe).
        std::array<std::optional<ReflectionProbe>, kMaxReflectionProbes>
              reflectionProbes;
        Vec3  ambientColor     = Vec3(1.0f);
        float ambientIntensity = 0.03f;

        // --- Sky (window path; the model preview keeps its own background) ---
        /// Sky drawn where the deferred depth is empty. Clear uses clearColor.
        SkyMode skyMode = SkyMode::Clear;
        /// Scales the procedural sky radiance (zenith.w in the shader).
        float skyIntensity = 1.0f;
        /// Procedural gradient: zenith (straight up), horizon and ground below
        /// it.
        Vec3 skyZenithColor  = Vec3(0.20f, 0.42f, 0.85f);
        Vec3 skyHorizonColor = Vec3(0.70f, 0.80f, 0.92f);
        Vec3 skyGroundColor  = Vec3(0.18f, 0.16f, 0.14f);
        /// Direction towards the sun, +Y up. Normalised on use; zero disables
        /// the sun.
        Vec3 skySunDirection = Vec3(0.4f, 0.7f, 0.3f);
        /// Sun glow intensity. 0 disables the sun.
        float skySunIntensity = 0.0f;

        // --- Shadow maps (prefer SetShadowQuality) ---
        /// Last active preset. RenderFlags::Shadows controls enablement.
        ShadowQuality shadowQuality = ShadowQuality::High;
        /// Lower bound of the shadow visibility (0 = fully dark allowed).
        float       shadowMinVisibility = 0.0f;
        RenderFlags renderFlags =
            RenderFlags::Shadows | RenderFlags::Ssao | RenderFlags::Bloom;
        /// Physical 128x128 pages shared by the sun and local lights
        /// (64 KiB each; 2048 = 128 MiB). Clamped to [64, 4096].
        std::uint32_t vsmPhysicalPages = VsmSettings {}.physicalPages;
        /// Virtual shadow map texel size relative to a screen pixel: 1 =
        /// about one texel per pixel, 2 = half the resolution (fewer
        /// pages, softer), 0.5 = sharper.
        float         vsmResolutionScale = VsmSettings {}.resolutionScale;
        float         vsmLocalTexelScale = VsmSettings {}.localTexelScale;
        std::uint32_t vsmMaxLocalViews   = VsmSettings {}.maxLocalViews;
        VsmFilter     vsmFilter          = VsmSettings {}.filter;
        /// Depth buffer precision.
        DepthPrecision depthPrecision = DepthPrecision::Standard;

        /// Screen-space diameter (px) at which cull keeps LOD0. Lower =
        /// switch to coarser LODs sooner.
        float meshLodPixelRef = 128.0f;
        /// Diameter shrink factor per LOD step (must be > 1).
        float meshLodStep = 1.75f;

        /// Added to the mip level of material textures, on top of the
        /// upscaler's bias. Negative = sharper, positive = blurrier.
        float textureMipBias = 0.0f;

        /// 1 = full, 2 = half, 4 = quarter of render extent.
        std::uint32_t ssaoResolutionDivisor = 2;
        /// Occlusion search radius in view-space meters.
        /// Human-scale creases ≈ 0.3–1.0.
        float ssaoRadius = 0.5f;
        /// Occluders this close to the tangent plane are ignored (acne).
        float             ssaoBias          = 0.025f;
        float             ssaoPower         = 1.0f;
        float             ssaoIntensity     = 1.0f;
        DeferredDebugView deferredDebugView = DeferredDebugView::None;

        BloomQuality  bloomQuality           = BloomQuality::Medium;
        std::uint32_t bloomResolutionDivisor = 2;
        /// Linear HDR luminance. Zero includes the whole scene.
        float bloomThreshold    = 0.75f;
        float bloomExtractScale = 1.0f;
        float bloomStrength     = 0.8f;

        /// Fraction of the next coarser level mixed in at each step.
        float bloomScatter = 0.8f;

        /// Motion blur: fraction of the frame interval blurred, and the clamp
        /// on the blur length in pixels (used with RenderFlags::MotionBlur).
        float motionBlurShutter   = 0.5f;
        float motionBlurMaxPixels = 24.0f;

        /// Temporal upscaler (see UpscalerKind). Stays None until the
        /// selected backend is implemented; it then becomes the default.
        UpscalerKind upscaler = UpscalerKind::None;

        /// Render scale preset used when the upscaler is active.
        UpscalerQuality upscalerQuality = UpscalerQuality::Quality;

        /// RCAS-style sharpening of the upscaler output: 0 = off (exact
        /// copy), 1 = strongest. Applies to every upscaler backend and needs
        /// no rebuild when changed.
        float sharpness = 0.0f;

        /// When AnimFlags::Lod is unset, every skinned actor evaluates / skins
        /// each frame.
        AnimFlags animFlags = AnimFlags::Lod | AnimFlags::QuantizeJoints;
        /// Target pose updates/sec for tiers 0..3 (Near→Far). Capped by FPS.
        float animLodHz[4] = { 60.f, 30.f, 15.f, 8.f };
        /// Leave tier i toward i+1 when distance exceeds (metres).
        float animLodExitDist[3] = { 20.f, 38.f, 55.f };
        /// Enter tier i from i+1 when distance falls below (hysteresis).
        float animLodEnterDist[3] = { 17.f, 32.f, 48.f };
        /// Clip bake rate used by apps that call BakeClip with this knob.
        float animBakeHz = 30.f;

        /// GPU anim clip header slots (instances reference them by index).
        /// Validated by the GPU anim pass builder; 1..4096. Default 32.
        std::uint32_t gpuAnimClipCapacity = 32;
        /// Skeletons resident at once in the GPU anim atlas (instances
        /// reference them by skeletonSlot). Validated by the GPU anim pass
        /// builder; 1..4096. Default 1024, about 15 MiB of buffers.
        std::uint32_t gpuAnimSkeletonCapacity = 1024;
        /// Bytes of GPU joint sample pool shared by all resident clips. The
        /// sample count follows the active stride (48 B float, 16 B quant).
        /// Default 3 MiB: 65536 float or 196608 quantized samples.
        std::uint64_t gpuAnimBakeBytes = 3ull * 1024ull * 1024ull;
    };

    /// Validated active settings, independent of the enable flag.
    [[nodiscard]] FRA_API VsmSettings
                 GetVsmSettings(const WindowOptions& options);
    FRA_API void ApplyVsmSettings(WindowOptions& options, VsmSettings settings);

    FRA_API void ApplyShadowQuality(WindowOptions& options,
                                    ShadowQuality  quality);

    FRA_API void ApplySsaoQuality(WindowOptions& options, SsaoQuality quality);

    FRA_API void ApplyBloomQuality(WindowOptions& options,
                                   BloomQuality   quality);

    FRA_API void ApplyAnimationQuality(WindowOptions&   options,
                                       AnimationQuality quality);

    [[nodiscard]] FRA_API float AnimLodHz(const WindowOptions& o,
                                          std::uint8_t         tier);

    [[nodiscard]] FRA_API float AnimLodMinHz(const WindowOptions& o);

    /**
     * @brief Advance a per-actor LOD accumulator; true when a pose update
     * is due this display frame. Rate is wall-clock Hz (capped by FPS).
     */
    FRA_API bool ConsumeAnimLodTick(float& accum, float dt, float hz);

    /**
     * @brief Hysteresis tier update (0 Near … 3 Far) from camera distance.
     */
    FRA_API void UpdateAnimLodTier(const WindowOptions& o, std::uint8_t& tier,
                                   float dist);
} // namespace FREYA_NAMESPACE
