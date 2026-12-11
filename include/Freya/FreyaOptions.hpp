#pragma once

#include "Freya/Config.hpp"
#include "Freya/Core/Flags.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Preset budgets for shadow map resolution, cascade / spot /
     * point slots, and soft-shadow Poisson tap count.
     *
     * Applied via FreyaOptionsBuilder::SetShadowQuality. Individual
     * setters still override fields after the preset.
     */
    enum class ShadowQuality
    {
        Low,    ///< 512², 2 cascades, 2 spot, 2 point, 4 taps
        Medium, ///< 1024², 3 cascades, 4 spot, 2 point, 8 taps
        High,   ///< 2048², 4 cascades, 4 spot, 2 point, 16 taps
        Ultra,  ///< 4096², full-res locals/mask, every-frame update, 16 taps
        Off     ///< skip shadow maps; lighting ignores castShadows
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
        /// Authored emissive radiance (before the kEmissiveIntensity gain).
        Emissive = 12,
    };

    [[nodiscard]] bool IsDeferredDebugActive(DeferredDebugView view);

    /// True when the view reads shadow data (VSM render + light tiles):
    /// the lit path and the Shadows view. Other debug views skip it.
    [[nodiscard]] bool DebugViewNeedsShadowData(DeferredDebugView view);

    /// True when the view reads SSAO: the lit path and the SSAO views.
    [[nodiscard]] bool DebugViewNeedsSsao(DeferredDebugView view);

    /**
     * @brief Bloom resolution + extract / composite strength preset.
     */
    enum class BloomQuality
    {
        Low,    ///< quarter-res, higher threshold, weaker
        Medium, ///< half-res (default)
        High,   ///< half-res, stronger bloom
        Ultra,  ///< full-res, strongest
        Off     ///< composite bloom tap cleared to black
    };

    /**
     * @brief Animation rate LOD preset (crowd / many skinned actors).
     *
     * Controls distance bands and per-tier pose update rates in Hz
     * (wall-clock), independent of display FPS. Playback never freezes:
     * skipped frames keep the last skin palette. Applied via
     * FreyaOptionsBuilder::SetAnimationQuality.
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
     * @brief Window presentation flags (PascalCase bitmask).
     */
    enum class WindowFlags : std::uint32_t
    {
        None       = 0,
        VSync      = 1u,
        Fullscreen = 2u
    };

    /**
     * @brief Render pipeline feature flags (PascalCase bitmask).
     */
    enum class RenderFlags : std::uint32_t
    {
        None    = 0,
        Shadows = 1u,
        Ssao    = 2u,
        Bloom   = 8u,
        /// No effect: the directional shadow mask was replaced by the
        /// virtual shadow map. Kept for source compatibility.
        ShadowMask = 16u,
        ReverseZ   = 32u,
        Fxaa       = 64u,
        /// Per-pixel motion blur on the opaque scene, driven by the G-buffer
        /// velocity (tune with motionBlurShutter / motionBlurMaxPixels). Off by
        /// default.
        MotionBlur = 128u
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
     * @brief Pixel extent used by FreyaOptions helpers (Vulkan-free).
     */
    struct Extent2D
    {
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
    };

    /**
     * @brief Scales a full render extent by an integer divisor (≥1).
     */
    Extent2D ScaledExtent(Extent2D full, std::uint32_t divisor);
    /// Absolute side length wins when >0; otherwise cascadeRes / divisor.
    std::uint32_t ResolveShadowSideResolution(std::uint32_t cascadeResolution,
                                              std::uint32_t absolute,
                                              std::uint32_t divisor);

    /**
     * @brief Global configuration options for Freya engine.
     */
    struct FreyaOptions
    {
        std::string   title     = "Freya Window";
        std::uint32_t width     = 800;
        std::uint32_t height    = 600;
        WindowFlags windowFlags = WindowFlags::VSync | WindowFlags::Fullscreen;
        std::uint32_t sampleCount  = 1;
        std::uint32_t frameCount   = 3;
        glm::vec4     clearColor   = { 0.0f, 0.0f, 0.0f, 0.0f };
        float         drawDistance = 1000.0f;
        std::uint32_t maxLights    = 1024;
        float         iblIntensity = 0.7f;
        float         exposure     = 0.7f;
        std::string   environmentMapPath =
            "./Resources/Environments/studio_small_09_4k.hdr";
        glm::vec3 ambientColor     = glm::vec3(1.0f);
        float     ambientIntensity = 0.03f;

        // --- Shadow maps (prefer SetShadowQuality presets) ---
        /// No effect: the sun uses the virtual shadow map.
        std::uint32_t shadowCascadeCount  = 4;
        std::uint32_t shadowMapResolution = 2048;
        float         shadowBias          = 0.002f;
        /// World-space penumbra radius hint (scaled by cascade texel size).
        float shadowLightSize = 0.03f;
        /// Soft-shadow kernel clamp in shadow-map texels.
        float         shadowMaxSoftness   = 8.0f;
        float         shadowMinVisibility = 0.0f;
        std::uint32_t maxSpotShadows      = 4;
        std::uint32_t maxPointShadows     = 2;
        std::uint32_t shadowSampleCount   = 16;
        /// No effect (cascades were replaced by the virtual shadow map).
        float shadowCascadeBlend = 0.0f;
        /// No effect (cascades were replaced by the virtual shadow map).
        float       shadowCascadeDistance = 80.0f;
        RenderFlags renderFlags =
            RenderFlags::Shadows | RenderFlags::Ssao | RenderFlags::Bloom;
        /// No effect (the directional shadow mask was removed).
        std::uint32_t shadowMaskResolutionDivisor = 2;
        /// No effect (the virtual shadow map caches pages instead).
        std::uint32_t shadowCascadeUpdatePeriod = 2;
        /// Absolute point cube face size; 0 = shadowMapResolution / divisor.
        std::uint32_t shadowPointResolution        = 0;
        std::uint32_t shadowPointResolutionDivisor = 2;
        /// Absolute spot map size; 0 = cascade res / divisor.
        std::uint32_t shadowSpotResolution        = 0;
        std::uint32_t shadowSpotResolutionDivisor = 2;
        /// When >1, rebuild a stable point cube every N frames.
        std::uint32_t shadowPointUpdatePeriod = 2;
        /// Physical 128x128 pages of the sun's virtual shadow map
        /// (64 KiB each; 2048 = 128 MiB). Clamped to [64, 4096].
        std::uint32_t vsmPhysicalPages = 2048;
        /// Virtual shadow map texel size relative to a screen pixel: 1 =
        /// about one texel per pixel, 2 = half the resolution (fewer
        /// pages, softer), 0.5 = sharper.
        float vsmResolutionScale = 1.0f;
        /// Depth buffer precision.
        DepthPrecision depthPrecision = DepthPrecision::Standard;

        std::string shaderRoot = "./Resources/Shaders";
        /// GLSL source tree mirroring shaderRoot (e.g. the repo's
        /// `Shaders/`). When set, a request for `<shaderRoot>/X/y.frag.spv`
        /// compiles `<shaderSourceRoot>/X/y.frag` at runtime if that file
        /// exists. Empty = load SPIR-V as built. Process-wide: read from
        /// the options the application starts with.
        std::string shaderSourceRoot;
        /// Watch every loaded shader (GLSL sources, their includes and
        /// `.spv` files) and rebuild the renderers' pipelines when one
        /// changes and recompiles cleanly. Process-wide like
        /// shaderSourceRoot.
        bool shaderHotReload = false;

        /// Pipeline cache blob from SavePipelineCache() of an earlier run.
        /// Used when non-empty. A blob built for another GPU or driver is
        /// discarded and the cache starts empty (logged as a warning).
        std::vector<std::byte> pipelineCacheData;

        /// Binary file read at device creation when pipelineCacheData is
        /// empty. A missing or unreadable file starts an empty cache.
        std::string pipelineCachePath;

        /// Debug: the frame loop reports VK_ERROR_DEVICE_LOST after this many
        /// frames, to exercise device recreation on a healthy device. 0 = off.
        std::uint32_t debugForceDeviceLostFrame = 0;

        /// Screen-space diameter (px) at which cull keeps LOD0. Lower =
        /// switch to coarser LODs sooner.
        float meshLodPixelRef = 128.0f;
        /// Diameter shrink factor per LOD step (must be > 1).
        float meshLodStep = 1.75f;

        /// 1 = full, 2 = half, 4 = quarter of render extent.
        std::uint32_t ssaoResolutionDivisor = 2;
        /// Hemisphere radius in view-space meters (LearnOpenGL SSAO).
        /// Human-scale creases ≈ 0.3–1.0.
        float ssaoRadius = 0.5f;
        /// View-Z acne bias (LearnOpenGL default 0.025).
        float             ssaoBias          = 0.025f;
        float             ssaoPower         = 1.5f;
        float             ssaoIntensity     = 0.5f;
        DeferredDebugView deferredDebugView = DeferredDebugView::None;

        std::uint32_t bloomResolutionDivisor = 2;
        float         bloomThreshold         = 0.75f;
        float         bloomExtractScale      = 1.0f;
        float         bloomStrength          = 0.8f;

        /// Motion blur: fraction of the frame interval blurred, and the clamp
        /// on the blur length in pixels (used with RenderFlags::MotionBlur).
        float motionBlurShutter   = 0.5f;
        float motionBlurMaxPixels = 24.0f;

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
    };

    void ApplyShadowQuality(FreyaOptions& options, ShadowQuality quality);

    void ApplySsaoQuality(FreyaOptions& options, SsaoQuality quality);

    void ApplyBloomQuality(FreyaOptions& options, BloomQuality quality);

    void ApplyAnimationQuality(FreyaOptions& options, AnimationQuality quality);

    [[nodiscard]] float AnimLodHz(const FreyaOptions& o, std::uint8_t tier);

    [[nodiscard]] float AnimLodMinHz(const FreyaOptions& o);

    /**
     * @brief Advance a per-actor LOD accumulator; true when a pose update
     * is due this display frame. Rate is wall-clock Hz (capped by FPS).
     */
    bool ConsumeAnimLodTick(float& accum, float dt, float hz);

    /**
     * @brief Hysteresis tier update (0 Near … 3 Far) from camera distance.
     */
    void UpdateAnimLodTier(const FreyaOptions& o, std::uint8_t& tier,
                           float dist);
} // namespace FREYA_NAMESPACE
