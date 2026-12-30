#ifndef PBR_LIGHT_INC
#define PBR_LIGHT_INC

// Smooth window that takes a light to exactly zero at its influence
// range, so tile culling can drop it there without a visible edge
// (Karis 2013). range <= 0 means unbounded.
float LightRangeWindow(float dist, float range) {
    if (range <= 0.0)
        return 1.0;
    float x  = dist / range;
    float x2 = x * x;
    float t  = clamp(1.0 - x2 * x2, 0.0, 1.0);
    return t * t;
}

// Falloff of a punctual light. A negative radius marks a Physical window:
// candela over the squared distance, floored at 1 cm.
float PunctualAttenuation(float dist, float radius, float range)
{
    float falloff = radius < 0.0 ? 1.0 / max(dist * dist, 1e-4)
                                 : radius / (dist * dist + 1.0);
    return falloff * LightRangeWindow(dist, range);
}

// Point / directional / spot / area-as-point. The deferred and translucent
// passes shade area rects with LTC (ltc.inc); this fallback is for paths
// without the LTC tables.
void resolveLight(vec3 lightPos, float lightType, float radius, float range,
                  vec3 lightDir, float innerCutoff, float outerCutoff,
                  vec3 worldPos, out vec3 L, out float attenuation) {
    L = vec3(0.0);
    attenuation = 1.0;

    if (lightType < 0.5) {
        vec3 toLight = lightPos - worldPos;
        float dist = length(toLight);
        L = normalize(toLight);
        attenuation = PunctualAttenuation(dist, radius, range);
    } else if (lightType < 1.5) {
        L = -normalize(lightDir);
        attenuation = 1.0;
    } else if (lightType < 2.5) {
        vec3 toLight = lightPos - worldPos;
        float dist = length(toLight);
        L = normalize(toLight);

        float spotCos = dot(L, -normalize(lightDir));
        float spotFactor = smoothstep(outerCutoff, innerCutoff, spotCos);
        attenuation = spotFactor * PunctualAttenuation(dist, radius, range);
    } else {
        vec3 toLight = lightPos - worldPos;
        float dist = length(toLight);
        L = normalize(toLight);
        attenuation = PunctualAttenuation(dist, radius, range);
    }
}

#endif
