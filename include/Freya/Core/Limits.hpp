#pragma once

#include "Freya/Config.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    /// Hard cap on analytical lights (WindowOptions::maxLights is clamped
    /// to it). Point/spot lights are tile-culled, so the per-pixel cost
    /// follows the lights that reach a pixel, not this count.
    constexpr std::uint32_t kMaxLights         = 4096;
    constexpr std::uint32_t kMaxShadowCascades = 4;
    constexpr std::uint32_t kMaxSpotShadows    = 4;
    constexpr std::uint32_t kMaxPointShadows   = 2;
    constexpr std::uint32_t kMaxMaterialSets   = 1024;

    constexpr std::uint32_t kGpuAnimMaxJoints    = 128;
    constexpr std::uint32_t kGpuAnimMaxInstances = 2048;
    /// @deprecated Legacy clip cap kept for source compatibility. The cache is
    /// sized by WindowOptions::gpuAnimClipCapacity (default 32) and reported by
    /// GpuAnimationSystem::GetClipCapacity.
    [[deprecated("use WindowOptions::gpuAnimClipCapacity")]]
    constexpr std::uint32_t kGpuAnimMaxClips = 24;

    /// Sentinel bone palette offset: instance is not skinned.
    constexpr std::uint32_t kNoSkin = 0xFFFFFFFFu;

    /// Pick miss / no-entity id for instance uploads.
    constexpr std::uint32_t kPickMissId = 0xFFFFFFFFu;

    enum class LightType : std::uint32_t
    {
        Point       = 0,
        Directional = 1,
        Spot        = 2,
        Area        = 3,
    };

} // namespace FREYA_NAMESPACE
