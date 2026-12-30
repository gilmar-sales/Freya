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

// Height-correlated Smith masking and shadowing, divided by the 4 NdotV NdotL
// of the BRDF (Heitz 2014, Filament 4.4.2): specular = D * V * F.
float VisibilitySmithGGX(float NdotV, float NdotL, float roughness) {
    float a = max(roughness, kMinRoughness);
    a *= a;
    float a2 = a * a;
    float v = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float l = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(v + l, 1e-5);
}

// brdfLUT holds the split sum: one bounce reflects F0 * dfg.x + dfg.y of a
// uniform environment. This gain returns what rough surfaces lose by ignoring
// the further bounces, for analytical lights (Filament 4.7.2).
vec3 EnergyCompensation(vec3 F0, vec2 dfg) {
    return 1.0 + F0 * (1.0 / max(dfg.x + dfg.y, 1e-3) - 1.0);
}

// Reflectance at grazing angles: 1 for any real surface. It only fades for an
// F0 below 0.02, so that specular_weight 0 leaves no rim (Filament 5.6.2).
float SpecularF90(vec3 F0) {
    return clamp(dot(F0, vec3(16.5)), 0.0, 1.0);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (SpecularF90(F0) - F0) *
                    pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Visibility for the clearcoat lobe (Kelemen 2001, Filament 4.9.2).
float VisibilityKelemen(float LdotH) {
    return 0.25 / max(LdotH * LdotH, 1e-4);
}

// Base F0 below a coat of IOR 1.5: the interface is with the coat, not with
// air (Filament 4.9.6).
vec3 CoatedBaseF0(vec3 F0, float clearcoat) {
    vec3 root = sqrt(F0);
    vec3 ratio = (1.0 - 5.0 * root) / (5.0 - root);
    return mix(F0, clamp(ratio * ratio, 0.0, 1.0), clearcoat);
}

// How much of a specular lobe the ambient occlusion hides: rough lobes see
// what the diffuse does, smooth ones little of the occluders except at grazing
// angles (Lagarde 2014, Filament 5.6.2).
float SpecularOcclusion(float NdotV, float ao, float roughness) {
    float alpha = roughness * roughness;
    return clamp(pow(NdotV + ao, exp2(-16.0 * alpha - 1.0)) - 1.0 + ao, 0.0,
                 1.0);
}

#endif
