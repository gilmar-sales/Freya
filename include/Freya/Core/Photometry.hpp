#pragma once

#include "Freya/Config.hpp"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Meaning of light intensities and of the exposure of a window.
     *
     * Physical expects 1 world unit = 1 m: directional lights in lux, point
     * and spot lights in candela, area lights, emissive and sky in nits
     * (cd/m2), ambient in lux, and an exposure given in EV100.
     */
    enum class LightUnits : std::uint32_t
    {
        Relative = 0, ///< unitless intensities and an exposure multiplier
        Physical,
    };

    /// EV100 of camera settings: f-number, shutter time in seconds and ISO.
    inline float Ev100FromCamera(const float aperture,
                                 const float shutterSeconds, const float iso)
    {
        return std::log2(aperture * aperture / shutterSeconds * 100.0f / iso);
    }

    /// Multiplier that takes a luminance in nits to the tonemapper input:
    /// the luminance that saturates a sensor at this EV100 maps to 1.
    inline float ExposureFromEv100(const float ev100)
    {
        return 1.0f / (1.2f * std::exp2(ev100));
    }

    /// Candela of a point light emitting @p lumens in every direction.
    inline float LumensToCandela(const float lumens)
    {
        return lumens / (4.0f * std::numbers::pi_v<float>);
    }

    /// Candela of a spot light of @p lumens. The reflector absorbs the rest,
    /// so the cone angle does not change the brightness.
    inline float SpotLumensToCandela(const float lumens)
    {
        return lumens / std::numbers::pi_v<float>;
    }

    /// Nits of a one-sided rectangle emitting @p lumens.
    inline float AreaLumensToNits(const float lumens, const float halfWidth,
                                  const float halfHeight)
    {
        return lumens /
               (4.0f * halfWidth * halfHeight * std::numbers::pi_v<float>);
    }
} // namespace FREYA_NAMESPACE
