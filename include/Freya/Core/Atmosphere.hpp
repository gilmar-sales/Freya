#pragma once

#include "Freya/Asset/AssetFlags.hpp"
#include "Freya/Config.hpp"
#include "Freya/Math/Math.hpp"

#include <algorithm>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Global wind acting on instances packed with PackWind().
     *
     * May change every frame (weather cycles): the renderer integrates the
     * motion itself, so changing speed or direction never makes anything jump.
     */
    struct WindSettings
    {
        Vec2  direction    = Vec2(1.0f, 0.0f); ///< world XZ, any length
        float strength     = 0.0f;  ///< sway of a 1 m plant in metres; 0 = off
        float speed        = 4.0f;  ///< gust travel speed, m/s
        float gustStrength = 0.5f;  ///< 0..1, how much gusts modulate the sway
        float gustSize     = 12.0f; ///< metres between gust fronts
        float turbulence   = 0.25f; ///< 0..1, small fast flutter
    };

    /// Procedural volumetric cloud layer, drawn where the depth is empty.
    struct CloudSettings
    {
        bool          enabled   = false;
        float         coverage  = 0.45f;   ///< 0 clear .. 1 overcast
        float         density   = 1.0f;    ///< extinction scale
        float         altitude  = 1500.0f; ///< layer bottom, world Y in metres
        float         thickness = 900.0f;  ///< metres
        float         scale     = 1.0f;    ///< feature size multiplier
        float         detail    = 0.5f;    ///< 0..1 edge erosion
        float         speed = 10.0f; ///< drift along the wind direction, m/s
        Vec3          color = Vec3(1.0f); ///< albedo tint
        std::uint32_t steps = 48;         ///< primary raymarch steps (quality)

        // Distribution (the weather map is rebuilt when these change).
        float         clusterExponent = 1.9f; ///< b of the size law n(D) ~ D^-b
        float         minSize         = 300.0f;  ///< smallest cloud diameter, m
        float         maxSize         = 4000.0f; ///< largest cloud diameter, m
        float         clumping        = 0.6f;    ///< 0 even .. 1 tight groups
        float         type            = 0.75f;   ///< 0 stratus .. 1 cumulus
        std::uint32_t seed            = 1;
    };

    /// Regions beyond this count are ignored.
    inline constexpr std::uint32_t kMaxCloudRegions = 8;

    /// A weather zone fixed in the world (it does not drift with the wind).
    /// Inside `radius` it replaces the global values; they blend back over
    /// `falloff` metres. Later regions apply over earlier ones.
    struct CloudRegion
    {
        Vec2  center   = Vec2(0.0f, 0.0f); ///< world XZ
        float radius   = 500.0f;
        float falloff  = 300.0f;
        float coverage = 0.8f;
        float density  = 1.0f;
        float type     = 0.75f;
    };

    /**
     * @brief Makes an instance sway with the wind.
     *
     * Bits 8..15 of the flags hold the weight and bits 16..31 the height in
     * centimetres of the instance pivot above the base of its plant, so the
     * parts of one plant bend together. Shaders/Include/wind.inc decodes both.
     */
    [[nodiscard]] constexpr SceneInstanceFlags PackWind(
        const SceneInstanceFlags flags, const float weight,
        const float pivotHeight = 0.0f)
    {
        const auto w = static_cast<std::uint32_t>(
            std::clamp(weight, 0.0f, 1.0f) * 255.0f + 0.5f);
        const auto h = static_cast<std::uint32_t>(
            std::clamp(pivotHeight * 100.0f, 0.0f, 65535.0f) + 0.5f);
        const auto low = static_cast<std::uint32_t>(flags) & 0xFFu;
        return static_cast<SceneInstanceFlags>(
            w == 0 ? low : low | (w << 8u) | (h << 16u));
    }
} // namespace FREYA_NAMESPACE
