#ifndef SSR_INC
#define SSR_INC

// Screen-space reflection fades. Mirrored on the CPU by
// src/Freya/Core/Lighting/SsrMath.hpp (the fade functions and SsrConfidence,
// which multiplies them as ssr.comp does), covered by SsrMathSpec: change both.

// Width of the screen-edge fade, in UV units.
const float kSsrEdgeFadeWidth = 0.08;

// Fades a hit towards the screen border, where the depth buffer runs out.
float SsrEdgeFade(vec2 uv)
{
    vec2 d = min(uv, 1.0 - uv);
    return smoothstep(0.0, kSsrEdgeFadeWidth, min(d.x, d.y));
}

// Full strength up to 60% of maxRoughness, zero at maxRoughness.
float SsrRoughnessFade(float roughness, float maxRoughness)
{
    if (roughness >= maxRoughness)
        return 0.0;
    return 1.0 - smoothstep(0.6 * maxRoughness, maxRoughness, roughness);
}

// Fades hits near the end of the ray, so a ray cut at maxDistance does not
// pop out.
float SsrDistanceFade(float t, float maxDistance)
{
    return 1.0 - smoothstep(0.8 * maxDistance, maxDistance, t);
}

#endif
