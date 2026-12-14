#pragma once

#include <algorithm>
#include <cstdint>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    /// Workgroup edge of ssr.comp (8 x 8 threads).
    inline constexpr std::uint32_t kSsrWorkgroupSize = 8;

    /// Push constants of ssr.comp (the SsrPush block there). 32 bytes.
    struct SsrPushConstants
    {
        float         maxRoughness = 0.4f;
        float         maxDistance  = 40.0f;
        float         thickness    = 0.5f;
        float         intensity    = 1.0f;
        std::uint32_t maxSteps     = 48;
        std::uint32_t reverseZ     = 0;
        std::uint32_t outWidth     = 0;
        std::uint32_t outHeight    = 0;
    };
    static_assert(sizeof(SsrPushConstants) == 32,
                  "SsrPushConstants must match the SsrPush block in ssr.comp");

    /// Resolution of the trace output: full render size, or half of it.
    struct SsrTraceSize
    {
        std::uint32_t width  = 1;
        std::uint32_t height = 1;
    };

    /// Trace size for a render extent. Half resolution rounds up, and each
    /// axis is at least one texel.
    [[nodiscard]] inline SsrTraceSize SsrTraceExtent(
        std::uint32_t width, std::uint32_t height, bool halfRes)
    {
        SsrTraceSize size;
        size.width  = std::max(halfRes ? (width + 1) / 2 : width, 1u);
        size.height = std::max(halfRes ? (height + 1) / 2 : height, 1u);
        return size;
    }

    /// Workgroups along one axis for a size, rounded up.
    [[nodiscard]] inline std::uint32_t SsrGroupCount(std::uint32_t size)
    {
        return (size + kSsrWorkgroupSize - 1) / kSsrWorkgroupSize;
    }

    /// Hermite interpolation, as GLSL smoothstep. A degenerate range is a
    /// step at edge0.
    [[nodiscard]] inline float SsrSmoothStep(float edge0, float edge1, float x)
    {
        if (edge1 <= edge0)
            return x < edge0 ? 0.0f : 1.0f;
        const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// Width of the screen-edge fade, in UV units (SsrEdgeFade in ssr.inc).
    inline constexpr float kSsrEdgeFadeWidth = 0.08f;

    /// Fades a hit towards the screen border. 1 inside, 0 on the edge.
    [[nodiscard]] inline float SsrEdgeFade(glm::vec2 uv)
    {
        const glm::vec2 d = glm::min(uv, glm::vec2(1.0f) - uv);
        return SsrSmoothStep(0.0f, kSsrEdgeFadeWidth, std::min(d.x, d.y));
    }

    /// Full strength up to 60% of maxRoughness, zero at maxRoughness.
    [[nodiscard]] inline float SsrRoughnessFade(float roughness,
                                                float maxRoughness)
    {
        if (roughness >= maxRoughness)
            return 0.0f;
        return 1.0f -
               SsrSmoothStep(0.6f * maxRoughness, maxRoughness, roughness);
    }

    /// Fades hits near the end of the ray (SsrDistanceFade in ssr.inc).
    [[nodiscard]] inline float SsrDistanceFade(float t, float maxDistance)
    {
        return 1.0f - SsrSmoothStep(0.8f * maxDistance, maxDistance, t);
    }

    /// Confidence of a hit: product of the fades and the intensity, clamped
    /// to [0, 1]. A miss has confidence 0 and keeps the IBL reflection.
    [[nodiscard]] inline float SsrConfidence(glm::vec2 hitUv,
                                             float     roughness,
                                             float     hitDistance,
                                             const SsrPushConstants& push)
    {
        const float c =
            SsrEdgeFade(hitUv) *
            SsrRoughnessFade(roughness, push.maxRoughness) *
            SsrDistanceFade(hitDistance, push.maxDistance) * push.intensity;
        return std::clamp(c, 0.0f, 1.0f);
    }
} // namespace FREYA_NAMESPACE
