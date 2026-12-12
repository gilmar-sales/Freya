#ifndef FOG_INC
#define FOG_INC

// Analytic exponential height fog. Mirrors src/Freya/Core/Lighting/FogMath.hpp.
// Requires, declared before this include:
//   lights     LightBuffer uniform (fogParams, fogColor, fogEnabled,
//              globalLightCount, viewPosition)
//   lightData  GpuLight storage buffer (directional lights are first)

const float kFogMaxExponent = 60.0;
const float kFogAnisotropy  = 0.6;

// Optical depth of density(y) = d * exp(-b * (y - h0)) over a view segment
// that starts at height originY, has vertical direction dirY and length
// `distance`.
float FogOpticalDepth(float density, float heightFalloff, float baseHeight,
                      float originY, float dirY, float distance)
{
    if (distance <= 0.0 || density <= 0.0)
        return 0.0;

    float a = density * exp(-heightFalloff * (originY - baseHeight));
    float x = clamp(heightFalloff * dirY * distance, -kFogMaxExponent,
                    kFogMaxExponent);
    float f = abs(x) < 1e-4 ? 1.0 - 0.5 * x : (1.0 - exp(-x)) / x;
    return a * distance * f;
}

// Henyey-Greenstein phase, normalised over the sphere. cosTheta is
// dot(viewRayDirection, towardLight).
float FogHenyeyGreenstein(float cosTheta, float g)
{
    float g2    = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * 3.14159265 * denom * sqrt(denom));
}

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
