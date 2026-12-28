#ifndef FOG_INC
#define FOG_INC

// Analytic exponential height fog. Mirrors src/Freya/Core/Lighting/FogMath.hpp.
// Requires, declared before this include:
//   lights     LightBuffer uniform (fogParams, fogColor, fogEnabled,
//              globalLightCount, viewPosition)
//   lightData  GpuLight storage buffer (directional lights are first)

#include "Include/fog_math.inc"

// Fogs linear, pre-exposure radiance seen at worldPos from eyePos. Callers
// skip sky pixels; this function does not know about them.
vec3 ApplyFog(vec3 radiance, vec3 worldPos, vec3 eyePos)
{
    if (lights.fogEnabled == 0u)
        return radiance;

    vec3  toPixel = worldPos - eyePos;
    float dist    = length(toPixel);
    vec3  dir     = toPixel / max(dist, 1e-5);
    float fogDist = max(dist - lights.fogParams.w, 0.0);

    float od = FogOpticalDepth(lights.fogParams.x, lights.fogParams.y,
                               lights.fogParams.z, eyePos.y, dir.y, fogDist);
    float T = exp(-min(od, kFogMaxExponent));

    // Forward in-scatter from the global directional lights.
    vec3  inscatter = lights.fogColor.rgb;
    float sunScale  = lights.fogColor.w;
    if (sunScale > 0.0)
    {
        for (uint i = 0u; i < lights.globalLightCount; ++i)
        {
            GpuLight light = lightData.items[i];
            if (abs(light.positionType.w - 1.0) > 0.5)
                continue; // directional only
            vec3  toLight = normalize(-light.directionInner.xyz);
            vec3  sun     = light.colorRadius.rgb * light.outerIntensity.y;
            float phase   = FogHenyeyGreenstein(dot(dir, toLight),
                                                kFogAnisotropy);
            // Scale by 4*pi so an isotropic lobe contributes sunScale.
            inscatter += sun * sunScale * phase * 4.0 * 3.14159265;
        }
    }

    return radiance * T + inscatter * (1.0 - T);
}

#endif
