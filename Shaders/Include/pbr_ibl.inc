#ifndef PBR_IBL_INC
#define PBR_IBL_INC

#include "pbr_brdf.inc"

// Requires samplerCube prefilterMap (GGX-prefiltered environment, one mip per
// roughness step, sampled with the reflection direction), brdfLUT, and UBO
// `lights.iblIntensity`.
// Diffuse irradiance: define FREYA_IBL_SH and declare `vec4 irradianceSh[9]`
// (order-2 SH of the irradiance map, see src/Freya/Internal/IrradianceSh.hpp)
// to skip the equirect fetch; otherwise sampler2D irradianceMap is read.

vec2 SampleSphericalMap(vec3 v) {
    vec2 uv = vec2(atan(v.z, v.x), asin(clamp(v.y, -1.0, 1.0)));
    uv *= vec2(0.15915494309, 0.31830988618);
    uv += 0.5;
    return uv;
}

#ifdef FREYA_IBL_SH
vec3 EvalIrradianceSh(vec3 n) {
    vec3 e = irradianceSh[0].rgb * 0.282095 +
             irradianceSh[1].rgb * (0.488603 * n.y) +
             irradianceSh[2].rgb * (0.488603 * n.z) +
             irradianceSh[3].rgb * (0.488603 * n.x) +
             irradianceSh[4].rgb * (1.092548 * n.x * n.y) +
             irradianceSh[5].rgb * (1.092548 * n.y * n.z) +
             irradianceSh[6].rgb * (0.315392 * (3.0 * n.z * n.z - 1.0)) +
             irradianceSh[7].rgb * (1.092548 * n.x * n.z) +
             irradianceSh[8].rgb * (0.546274 * (n.x * n.x - n.y * n.y));
    return max(e, vec3(0.0));
}
#endif

// Occlusion with the light that keeps bouncing inside the crease, fitted to
// path traced results (Jimenez 2016). Meant for diffuse light only.
vec3 MultiBounceAo(float ao, vec3 albedo) {
    vec3 a = 2.0404 * albedo - 0.3324;
    vec3 b = -4.7951 * albedo + 0.6417;
    vec3 c = 2.7552 * albedo + 0.6903;
    return max(vec3(ao), ((a * ao + b) * ao + c) * ao);
}

vec3 calculateIBL(vec3 N, vec3 V, vec3 albedo, float roughness, float metalness,
                  vec3 F0, float coatAtten, float ao) {
    float NdotV = max(dot(N, V), 0.0);
    vec3 R = reflect(-V, N);

#ifdef FREYA_IBL_SH
    vec3 irradiance = EvalIrradianceSh(N);
#else
    vec3 irradiance = texture(irradianceMap, SampleSphericalMap(N)).rgb;
#endif
    float maxLod = float(textureQueryLevels(prefilterMap) - 1);
    vec3 prefilteredColor = textureLod(prefilterMap, R, roughness * maxLod).rgb;
    vec2 dfg = texture(brdfLUT, vec2(NdotV, roughness)).rg;

    // Single scattering, then the further bounces between microfacets, which
    // act like a diffuse lobe (Fdez-Aguera, JCGT 2019).
    vec3 single = F0 * dfg.x + dfg.y;
    float lost = 1.0 - (dfg.x + dfg.y);
    vec3 Favg = F0 + (1.0 - F0) / 21.0;
    vec3 multiple = lost * single * Favg / (1.0 - Favg * lost);

    // Lambert takes what the specular lobe did not reflect. The map and the SH
    // hold irradiance, so the radiance is irradiance / pi.
    vec3 kD = albedo * (1.0 - metalness) * (1.0 - single - multiple);
    vec3 diffuse = (irradiance / PI) * (kD + multiple) *
                   MultiBounceAo(ao, albedo);
    vec3 specular = prefilteredColor * single *
                    SpecularOcclusion(NdotV, ao, roughness);

    // What the coat reflects never reaches the base.
    return (diffuse + specular) * coatAtten * lights.iblIntensity;
}

vec3 calculateClearcoatIBL(vec3 N, vec3 V, float coatRoughness,
                           float clearcoat, float ao) {
    if (clearcoat < 1e-3)
        return vec3(0.0);
    float NdotV = max(dot(N, V), 0.0);
    vec3 R = reflect(-V, N);
    vec3 F0c = kDielectricF0;
    float maxLod = float(textureQueryLevels(prefilterMap) - 1);
    vec3 prefilteredColor =
        textureLod(prefilterMap, R, coatRoughness * maxLod).rgb;
    vec2 brdf = texture(brdfLUT, vec2(NdotV, coatRoughness)).rg;
    return prefilteredColor * (F0c * brdf.x + brdf.y) * clearcoat *
           SpecularOcclusion(NdotV, ao, coatRoughness) * lights.iblIntensity;
}

#endif
