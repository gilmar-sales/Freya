#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Math.hpp"

#include <cstdint>
#include <string>

namespace FREYA_NAMESPACE
{
    /// Probe slots per window.
    inline constexpr std::uint32_t kMaxReflectionProbes = 4;

    /**
     * @brief Local specular environment of a box, typically a room.
     *
     * Surfaces inside the box reflect the probe's environment instead of the
     * global one. The reflection ray is intersected with the box, so what is
     * reflected keeps its place as the surface and the viewer move (parallax
     * correction). Diffuse light stays the global environment's.
     */
    struct ReflectionProbe
    {
        Vec3 position = Vec3(0.0f); ///< where the environment was captured
        Vec3 boxMin   = Vec3(-1.0f);
        Vec3 boxMax   = Vec3(1.0f);
        /// Distance inside the faces over which the probe fades in.
        float blendDistance = 0.5f;
        float intensity     = 1.0f;
        /// Equirectangular Radiance .hdr captured at `position`.
        std::string environmentMapPath;
    };
} // namespace FREYA_NAMESPACE
