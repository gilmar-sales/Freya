#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    /// Froxel slices along view depth. Exponential spacing: near slices are
    /// thin, where fog is dense and most visible.
    inline constexpr std::uint32_t kVolumetricSlices = 64;

    /// Depth of the first slice boundary, in world units.
    inline constexpr float kVolumetricNear = 0.5f;

    /// Screen pixels covered by one froxel column (12 px: 1080p gives the
    /// 160 x 90 grid of the roadmap).
    inline constexpr std::uint32_t kVolumetricTilePixels = 12;

    /**
     * @brief Continuous slice coordinate of a view depth.
     *
     * Slice i covers depths [DepthAtSlice(i), DepthAtSlice(i + 1)). The
     * result is clamped to [0, slices].
     */
    [[nodiscard]] inline float VolumetricSliceFromDepth(float depth,
                                                        float nearZ,
                                                        float farZ,
                                                        std::uint32_t slices)
    {
        const float d = std::clamp(depth, nearZ, farZ);
        return static_cast<float>(slices) * std::log(d / nearZ) /
               std::log(farZ / nearZ);
    }

    /// View depth at a (continuous) slice boundary.
    [[nodiscard]] inline float VolumetricDepthAtSlice(float slice,
                                                      float nearZ,
                                                      float farZ,
                                                      std::uint32_t slices)
    {
        return nearZ * std::pow(farZ / nearZ,
                                slice / static_cast<float>(slices));
    }

    /**
     * @brief Texture coordinate (w) of a view depth in the froxel volume.
     *
     * Texel i is centred at (i + 0.5) / slices, so the slice coordinate
     * divided by the slice count lands on the right texel centre.
     */
    [[nodiscard]] inline float VolumetricTexcoordFromDepth(
        float depth, float nearZ, float farZ, std::uint32_t slices)
    {
        return VolumetricSliceFromDepth(depth, nearZ, farZ, slices) /
               static_cast<float>(slices);
    }

    /// Far slice boundary for a configured maximum distance. Keeps at least
    /// two near distances of range so the slice mapping stays defined.
    [[nodiscard]] inline float VolumetricFarDepth(float maxDistance)
    {
        return std::max(maxDistance, 2.0f * kVolumetricNear);
    }

    /// Froxel columns for a render extent: ceil(extent / tile), at least 1.
    [[nodiscard]] inline std::uint32_t VolumetricGridAxis(
        std::uint32_t pixels, std::uint32_t tilePixels)
    {
        if (tilePixels == 0)
            return 1;
        const std::uint32_t n = (pixels + tilePixels - 1) / tilePixels;
        return n == 0 ? 1u : n;
    }

    /**
     * @brief Weight that turns a per-length scatter coefficient into the
     * in-scattered radiance of one slice.
     *
     * With extinction sigma over length dt, the slice adds
     * scatter * (1 - e^(-sigma dt)) / sigma, weighted by the transmittance
     * that reaches it. For sigma -> 0 this is scatter * dt. Mirrors
     * VolumetricSegmentWeight in Shaders/Volumetric/vol_integrate.comp.
     */
    [[nodiscard]] inline float VolumetricSegmentWeight(float sigma, float dt)
    {
        if (sigma < 1e-6f)
            return dt;
        return (1.0f - std::exp(-sigma * dt)) / sigma;
    }

    /// Transmittance of one slice: exp(-sigma dt).
    [[nodiscard]] inline float VolumetricSegmentTransmittance(float sigma,
                                                              float dt)
    {
        return std::exp(-std::max(sigma, 0.0f) * dt);
    }
} // namespace FREYA_NAMESPACE
