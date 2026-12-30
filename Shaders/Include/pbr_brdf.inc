#ifndef PBR_BRDF_INC
#define PBR_BRDF_INC

#include "pbr_common.inc"

// Trowbridge-Reitz. 1 - NdotH^2 comes from |N x H|^2 (Lagarde's identity),
// which keeps its precision at the peak, so the denominator needs no floor:
// D reaches 1 / (pi a^2), about 8e4 at kMinRoughness. (Filament 4.4.1.)
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = max(roughness, kMinRoughness);
    a *= a;
    float aNdotH = max(dot(N, H), 0.0) * a;
    vec3 NxH = cross(N, H);
    float k = a / (dot(NxH, NxH) + aNdotH * aNdotH);
    return k * k / PI;
}

float GeometrySchlickGGX(float NdotX, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-4);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    return GeometrySchlickGGX(NdotV, roughness) *
           GeometrySchlickGGX(NdotL, roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) *
                    pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

#endif
