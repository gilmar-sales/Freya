#pragma once

#include "Freya/Export.hpp"

#include "Freya/Core/Flags.hpp"
#include "Freya/Core/Limits.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    struct LightServiceGpu;

    /**
     * @brief Opaque light id (slot in LightService). Default is null.
     */
    class LightHandle
    {
      public:
        constexpr LightHandle() = default;

        constexpr explicit LightHandle(std::uint32_t index) :
            mIndex(index), mValid(true)
        {
        }

        [[nodiscard]] constexpr std::uint32_t Index() const { return mIndex; }

        [[nodiscard]] constexpr bool IsValid() const { return mValid; }

        constexpr explicit operator bool() const { return IsValid(); }

        constexpr auto operator<=>(const LightHandle&) const = default;

      private:
        std::uint32_t mIndex = 0;
        bool          mValid = false;
    };

    /**
     * @brief Per-light feature flags (PascalCase bitmask).
     */
    enum class LightFlags : std::uint32_t
    {
        None        = 0,
        CastShadows = 1u,
        Enabled     = 2u
    };

    /**
     * @brief Light source data for the lighting system (host API).
     *
     * In a LightUnits::Physical window @c color * @c intensity is in lux for
     * a directional light, candela for a point or spot light and nits for an
     * area light (see Photometry.hpp for lumens), and @c radius is ignored.
     *
     * In a LightUnits::Physical window @c color * @c intensity is in lux for
     * a directional light, candela for a point or spot light and nits for an
     * area light (see Photometry.hpp for lumens), and @c radius is ignored.
     *
     * GPU UBO packing converts @c type to float; apps use LightType.
     */
    struct Light
    {
        Vec3       position    = Vec3(0.0f);
        LightType  type        = LightType::Point;
        Vec3       color       = Vec3(1.0f);
        float      radius      = 10.0f;
        Vec3       direction   = Vec3(0.0f, -1.0f, 0.0f);
        float      innerCutoff = 0.9f;
        float      outerCutoff = 0.8f;
        float      intensity   = 1.0f;
        Vec3       tangent     = Vec3(1.0f, 0.0f, 0.0f);
        float      halfHeight  = 0.0f;
        LightFlags flags       = LightFlags::CastShadows | LightFlags::Enabled;
        /**
         * @brief Influence range of point / spot lights in world units.
         *
         * The light fades smoothly to zero at this distance and is culled
         * beyond it, so smaller ranges make lights cheaper. 0 (default)
         * derives it: where the light falls below 1% of unit radiance, or
         * below WindowOptions::lightCutoffLux in a Physical window.
         */
        float range = 0.0f;
    };

    /**
     * @brief Host staging record for concurrent light updates.
     *
     * BeginLightUploads → Reserve → UploadLightUploads (any thread) →
     * EndLightUploads. Valid @c handle applies as UpdateLight at End.
     */
    struct LightUpload
    {
        LightHandle handle {};
        Light       light {};
    };

    /**
     * @brief Influence range of a point / spot light: Light::range, or the
     * automatic range when that is 0 (where it falls below 1% of unit
     * radiance). Directional and area lights are unbounded (returns 0).
     * For Relative windows: see LightService::GetLightRange otherwise.
     */
    [[nodiscard]] FRA_API float EffectiveLightRange(const Light& light);

    FRA_API Light MakePointLight(const Vec3& position, const Vec3& color,
                                 float radius, float intensity = 1.0f);

    FRA_API Light MakeDirectionalLight(const Vec3& direction, const Vec3& color,
                                       float intensity = 1.0f);

    FRA_API Light MakeSpotLight(const Vec3& position, const Vec3& direction,
                                const Vec3& color, float radius,
                                float innerAngleRad, float outerAngleRad,
                                float intensity = 1.0f);

    FRA_API Light MakeAreaLight(const Vec3& center, const Vec3& normal,
                                const Vec3& tangent, float halfWidth,
                                float halfHeight, const Vec3& color,
                                float intensity = 1.0f);

    class FRA_API LightService
    {
      public:
        struct Impl;

        LightService(const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~LightService();

        LightService(const LightService&)            = delete;
        LightService& operator=(const LightService&) = delete;
        LightService(LightService&&) noexcept;
        LightService& operator=(LightService&&) noexcept;

        /**
         * @brief Adds a light. Returns a null handle when the pool is full.
         */
        LightHandle AddLight(const Light& light);
        /**
         * @brief Removes a light. Other LightHandles stay valid (free-list
         * slots); only @p handle becomes inert.
         */
        void RemoveLight(LightHandle handle);
        void UpdateLightPosition(LightHandle handle, const Vec3& position);
        void UpdateLight(LightHandle handle, const Light& light);
        const Light* GetLight(LightHandle handle) const;

        /**
         * @brief Partial field updates by handle. No-op for null / dead
         * handles. When a staging window is open, patches enqueue like
         * UpdateLightPosition.
         */
        void SetLightColor(LightHandle handle, const Vec3& color);
        void SetLightIntensity(LightHandle handle, float intensity);
        void SetLightDirection(LightHandle handle, const Vec3& direction);
        void SetLightRadius(LightHandle handle, float radius);

        void ClearLights();

        /**
         * @brief Per-frame cumulative light updates (thread-safe Upload).
         *
         * Begin → optional Reserve → Upload(span)* from any threads →
         * End.

         * * Join workers before End; Begin/Reserve/End are coordinator-only.

         * * End applies to the host pool; GPU pack remains in Update().
         */
        void BeginLightUploads();
        void ReserveLightUploads(std::uint32_t count);
        void UploadLightUploads(std::span<const LightUpload> uploads);
        void EndLightUploads();

        void Update(std::uint32_t frameIndex, const Vec3& viewPosition,
                    const Vec3& cameraForward);

        [[nodiscard]] std::uint32_t GetLightCount() const;
        [[nodiscard]] std::uint32_t GetMaxLights() const;
        [[nodiscard]] bool          HasLights() const;

        void  SetIblIntensity(float intensity);
        float GetIblIntensity() const;
        /// Relative windows only.
        void SetExposure(float exposure);
        /// Factor scene radiance is multiplied by this frame.
        float                    GetExposure() const;
        [[nodiscard]] LightUnits GetLightUnits() const;
        /// EffectiveLightRange in this window's units.
        [[nodiscard]] float GetLightRange(const Light& light) const;
        /// Exposure of a Physical window. Takes effect from the next frame.
        /// With auto exposure on, it only seeds the metering.
        void  SetEv100(float ev100);
        float GetEv100() const;
        /// Extra EV on top of the metered exposure while
        /// RenderFlags::AutoExposure is on. Takes effect from the next frame.
        void  SetAutoExposureCompensation(float ev);
        float GetAutoExposureCompensation() const;
        /// Fog parameters used while RenderFlags::Fog is on. Takes effect
        /// from the next frame.
        void                      SetFogSettings(const FogSettings& fog);
        [[nodiscard]] FogSettings GetFogSettings() const;
        /// Froxel volumetric fog parameters used while
        /// RenderFlags::VolumetricFog is on. Takes effect from the next frame.
        void SetVolumetricFogSettings(const VolumetricFogSettings& settings);
        [[nodiscard]] VolumetricFogSettings GetVolumetricFogSettings() const;
        void                                SetRenderFlags(RenderFlags flags);
        [[nodiscard]] RenderFlags           GetRenderFlags() const;

        /**
         * @brief Mute/unmute all lights of @p type at GPU pack / shadow
         * gather time. Host Light records are unchanged (apps can still
         * UpdateLight while muted).
         */
        void SetLightTypeFlags(LightType type, LightFlags flags);
        [[nodiscard]] LightFlags GetLightTypeFlags(LightType type) const;

        /**
         * @brief Enable/disable a single light by handle. Disabled lights
         * stay in the pool (handles remain valid); GPU pack zeros intensity
         * and ShadowPass skips them. No-op for null / dead handles.
         */
        void SetLightFlags(LightHandle handle, LightFlags flags);
        [[nodiscard]] LightFlags GetLightFlags(LightHandle handle) const;

      private:
        friend struct LightServiceGpu;

        void applyLightUpdate(LightHandle handle, const Light& light);
        void enqueueOrApplyUpdate(LightHandle handle, const Light& light);
        void mutateLight(LightHandle                        handle,
                         const std::function<void(Light&)>& mutate);

        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
