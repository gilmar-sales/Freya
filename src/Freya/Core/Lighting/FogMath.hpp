#pragma once

#include <algorithm>
#include <cmath>

namespace FREYA_NAMESPACE
{
    /// Exponent clamp for the height integral. Beyond this the transmittance
    /// is zero to float precision, and the clamp keeps the result finite.
    inline constexpr float kFogMaxExponent = 60.0f;

    /// Henyey-Greenstein anisotropy of the forward in-scatter lobe.
    inline constexpr float kFogAnisotropy = 0.6f;

    /**
     * @brief Optical depth of exponential height fog along a view segment.
     *
     * Integrates density(y) = density * exp(-heightFalloff * (y - baseHeight))
     * along a ray that starts at height originY, moves with vertical
     * component dirY (unit direction), and covers `distance` world units.
     *
     * Closed form: a * d * (1 - e^-x) / x with a = density(originY) and
     * x = heightFalloff * dirY * d. Mirrors FogOpticalDepth in
     * Shaders/Include/fog.inc.
     */
    [[nodiscard]] inline float FogOpticalDepth(
        float density,
        float heightFalloff,
        float baseHeight,
        float originY,
        float dirY,
        float distance)
    {
        if (distance <= 0.0f || density <= 0.0f)
            return 0.0f;

        const float a =
            density * std::exp(-heightFalloff * (originY - baseHeight));
        const float x = std::clamp(heightFalloff * dirY * distance,
                                   -kFogMaxExponent,
                                   kFogMaxExponent);
        const float f =
            std::abs(x) < 1e-4f ? 1.0f - 0.5f * x : (1.0f - std::exp(-x)) / x;
        return a * distance * f;
    }

    /// Fraction of light that survives the fog segment: exp(-opticalDepth).
    [[nodiscard]] inline float FogTransmittance(float opticalDepth)
    {
        return std::exp(-std::max(opticalDepth, 0.0f));
    }

    /**
     * @brief Henyey-Greenstein phase function, normalised to integrate to 1
     * over the sphere.
     *
     * cosTheta is dot(viewRayDirection, towardLight): +1 looks straight into
     * the light, which gives the forward-scatter peak for g > 0.
     */
    [[nodiscard]] inline float FogHenyeyGreenstein(float cosTheta, float g)
    {
        const float g2    = g * g;
        const float denom = std::max(1.0f + g2 - 2.0f * g * cosTheta, 1e-4f);
        return (1.0f - g2) / (4.0f * 3.14159265f * denom * std::sqrt(denom));
    }
} // namespace FREYA_NAMESPACE
