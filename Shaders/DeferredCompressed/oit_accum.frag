#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#include "Include/velocity.inc"

layout (location = 0) in vec3 inWorldPos;
layout (location = 1) in vec2 inTexCoord;
layout (location = 2) in vec3 inColor;
layout (location = 3) flat in uint inMaterialId;
layout (location = 4) in float inViewZ;
layout (location = 5) in vec3 inWorldNormal;
layout (location = 6) in vec3 inCurrClip;
layout (location = 7) in vec3 inPrevClip;

layout (location = 0) out vec4 outAccum;
layout (location = 1) out float outReveal;
// Weighted pixel velocity: sum(v * alpha * w / kVelocityWeight). Resolve
// divides by the same sum of alpha * w / kVelocityWeight (accum.a).
layout (location = 2) out vec2 outVelocity;

layout (set = 0, binding = 0) uniform ProjectionUniformBuffer {
    mat4 view;
    mat4 proj;
    vec4 ambientLight;
    vec4 _pad0;
    vec4 _pad1;
    vec4 _pad2;
    mat4 invViewProjection;
    mat4 prevViewProjection;
} pub;

layout (set = 1, binding = 0) uniform sampler2D uTextures[];

// Read by pbr_common.inc, so it must come before the includes.
#define PBR_DIFFUSE_SCALE 0.15
#include "Include/material_gpu.inc"
#include "Include/pbr_sample.inc"

layout (std430, set = 1, binding = 1) readonly buffer MaterialBuffer {
    MaterialGPU materials[];
};

#include "Include/light_data.inc"

layout (set = 2, binding = 0) uniform LightBuffer {
    vec4 viewPosition;
    vec4 cameraForward;
    uint lightCount;
    uint globalLightCount;
    float iblIntensity;
    float exposure;
    vec4  fogParams; // x density, y heightFalloff, z baseHeight, w distanceStart
    vec4  fogColor;  // rgb in-scatter color, w sunInScatter
    uint  fogEnabled;
} lights;

layout (std430, set = 2, binding = 1) readonly buffer LightDataBuffer {
    GpuLight items[];
} lightData;

#include "Include/fog.inc"

// Opaque HDR + IBL for transmission / refraction.
layout (set = 4, binding = 0) uniform sampler2D opaqueScene;
layout (set = 4, binding = 1) uniform sampler2D irradianceMap;
layout (set = 4, binding = 2) uniform samplerCube prefilterMap;
layout (set = 4, binding = 3) uniform sampler2D brdfLUT;
layout (set = 4, binding = 4) uniform sampler2D ltcMatrixMap;
layout (set = 4, binding = 5) uniform sampler2D ltcAmplMap;

const float kEmissiveIntensity = 1.25;

#include "Include/pbr_shade.inc"
#include "Include/ltc.inc"
#include "Include/pbr_ibl.inc"
#include "Include/specular_aa.inc"

// Upper bound of wboitWeight: scales the velocity sum into half-float range.
const float kVelocityWeight = 3e3;

float wboitWeight(float z, float a) {
    return clamp(a * max(1e-2, 3e3 * pow(1.0 - z / 200.0, 3.0)), 1e-2, 3e3);
}

void main() {
    MaterialGPU mat = materials[inMaterialId];

    vec4 albedoSample =
        texture(uTextures[nonuniformEXT(mat.albedoIndex)], inTexCoord,
                inMaterialMipBias);
    float baseAlpha = clamp(albedoSample.a * mat.albedoFactor.a, 0.0, 1.0);
    if (baseAlpha < 1e-4 && mat.transmission < 1e-3)
        discard;

    vec3 albedoLin =
        srgbToLinear(albedoSample.rgb) * inColor * mat.albedoFactor.rgb;
    vec3 emissiveLin =
        srgbToLinear(
            texture(uTextures[nonuniformEXT(mat.emissiveIndex)], inTexCoord,
                    inMaterialMipBias)
                .rgb) *
        mat.emissiveFactor.rgb * kEmissiveIntensity;

    float roughness;
    float metalness;
    float ao;
    SamplePbrMaps(mat, inTexCoord, roughness, metalness, ao);
    metalness = clamp(metalness, 0.0, 1.0);
    float clearcoat = clamp(mat.clearcoat, 0.0, 1.0);
    float coatRoughness = max(mat.clearcoatRoughness, kMinRoughness);
    float transmission = clamp(mat.transmission, 0.0, 1.0);
    float ior = max(mat.ior, 1.0);

    vec3 N = normalize(inWorldNormal);
    vec3 V = normalize(lights.viewPosition.xyz - inWorldPos);
    if (dot(N, V) < 0.0)
        N = -N;

    roughness     = FilterRoughness(roughness, N);
    coatRoughness = FilterRoughness(coatRoughness, N);

    vec3 F0 = mix(kDielectricF0, albedoLin, metalness);
    float NdotV = max(dot(N, V), 0.0);
    vec3 Fr = fresnelSchlick(NdotV, F0);
    float fresnelCoverage = max(Fr.r, max(Fr.g, Fr.b));
    float coatAtten =
        1.0 - clearcoat * fresnelSchlick(NdotV, kDielectricF0).r;
    // Coverage above keeps the uncoated F0: the coat reflects too.
    F0 = CoatedBaseF0(F0, clearcoat);

    vec3 ambient =
        pub.ambientLight.rgb * pub.ambientLight.a * albedoLin * 0.25 * ao;
    vec3 lit = ambient * coatAtten;
    if ((mat.flags & kMaterialFlagUnlit) == 0u) {
        // Translucents are not tile-culled (the tiles bound opaque depth);
        // a cheap range test skips the lights that cannot reach them.
        bool hasCoat = clearcoat > 1e-3;
        vec3 energy  = EnergyCompensation(
            F0, texture(brdfLUT, vec2(NdotV, roughness)).rg);
        for (uint i = 0u; i < lights.lightCount; ++i) {
            GpuLight light = lightData.items[i];
            float range = light.tangentRange.w;
            vec3 toLight = light.positionType.xyz - inWorldPos;
            if (i >= lights.globalLightCount && range > 0.0 &&
                dot(toLight, toLight) >= range * range)
                continue;
            if (light.positionType.w >= 2.5) {
                lit += calculateAreaLight(
                    light, inWorldPos, N, V, albedoLin, roughness, metalness,
                    F0, coatAtten, coatRoughness, clearcoat);
                continue;
            }
            lit += calculateLight(
                int(i), light.positionType.xyz, light.positionType.w,
                light.colorRadius.rgb, light.colorRadius.w, range,
                light.directionInner.xyz, light.directionInner.w,
                light.outerIntensity.x, light.outerIntensity.y, inWorldPos,
                N, V, albedoLin, roughness, metalness, F0, false,
                coatAtten, energy);
            if (hasCoat)
                lit += calculateClearcoatLight(
                    light.positionType.xyz, light.positionType.w,
                    light.colorRadius.rgb, light.colorRadius.w, range,
                    light.directionInner.xyz, light.directionInner.w,
                    light.outerIntensity.x, light.outerIntensity.y,
                    inWorldPos, N, V, coatRoughness, clearcoat);
        }

        lit += calculateIBL(N, V, albedoLin, roughness, metalness, F0,
                            coatAtten) *
               ao;
        lit += calculateClearcoatIBL(N, V, coatRoughness, clearcoat);
    }

    vec3 C;
    float alpha;
    if (transmission > 1e-3) {
        // Screen-space refraction bent by IOR / view-facing normal.
        vec2 sceneSize = vec2(textureSize(opaqueScene, 0));
        vec2 screenUV = gl_FragCoord.xy / max(sceneSize, vec2(1.0));
        float bend = (ior - 1.0) * 0.04 * transmission;
        vec3 viewN = normalize(mat3(pub.view) * N);
        vec2 refrUV = clamp(screenUV + viewN.xy * bend, vec2(0.001),
                            vec2(0.999));
        vec3 refracted = textureLod(opaqueScene, refrUV, 0.0).rgb * albedoLin;

        float T = transmission * (1.0 - fresnelCoverage);
        // The refracted background is already fogged in the opaque pass;
        // only this surface's own radiance takes fog.
        C = mix(ApplyFog(lit, inWorldPos, lights.viewPosition.xyz), refracted,
                T) +
            emissiveLin;
        // High coverage so WBOIT resolve does not re-composite opaque under
        // glass that already sampled the background.
        alpha = clamp(max(baseAlpha, mix(0.75, fresnelCoverage, 0.5)), 0.55,
                      1.0);
    } else {
        C = ApplyFog(lit * (1.0 - Fr) + lit * Fr * 2.5,
                     inWorldPos, lights.viewPosition.xyz) +
            emissiveLin;
        alpha = clamp(max(baseAlpha, fresnelCoverage * 0.85), 0.0, 1.0);
    }

    float w = wboitWeight(max(inViewZ, 1e-3), alpha);
    // The accumulation target is 16F: a sharp highlight times w overflows.
    C        = min(C, vec3(kMaxHdrRadiance / w));
    outAccum = vec4(C * alpha * w, alpha * w);
    outReveal = alpha;
    vec2 velocity = VelocityFromClip(inCurrClip, inPrevClip);
    outVelocity = velocity * (alpha * w / kVelocityWeight);
}
