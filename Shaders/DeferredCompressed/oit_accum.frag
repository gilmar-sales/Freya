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
layout (location = 8) flat in float inModelScale;

layout (location = 0) out vec4 outAccum;
layout (location = 1) out float outReveal;
// Weighted pixel velocity: sum(v * alpha * w / kVelocityWeight). Resolve
// divides by the same sum of alpha * w / kVelocityWeight (accum.a).
layout (location = 2) out vec2 outVelocity;
layout (location = 3) out vec4 outBackground;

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

// Opaque HDR (mipped) + IBL for transmission / refraction.
layout (set = 4, binding = 0) uniform sampler2D opaqueScene;
layout (set = 4, binding = 1) uniform sampler2D irradianceMap;
layout (set = 4, binding = 2) uniform samplerCube prefilterMap;
layout (set = 4, binding = 3) uniform sampler2D brdfLUT;
layout (set = 4, binding = 4) uniform sampler2D ltcMatrixMap;
layout (set = 4, binding = 5) uniform sampler2D ltcAmplMap;

#include "Include/pbr_shade.inc"
#include "Include/ltc.inc"
#define FREYA_PROBE_SET 4
#define FREYA_PROBE_MAPS_BINDING 6
#define FREYA_PROBE_BLOCK_BINDING 7
#include "Include/pbr_ibl.inc"
#include "Include/specular_aa.inc"
#include "Include/exposure.inc"

// Upper bound of wboitWeight: scales the velocity sum into half-float range.
const float kVelocityWeight = 3e3;

float wboitWeight(float z, float a) {
    return clamp(a * max(1e-2, 3e3 * pow(1.0 - z / 200.0, 3.0)), 1e-2, 3e3);
}

// Cubic B-spline reconstruction of one mip from four bilinear taps: the
// boxy texels of the chain would show through rough glass otherwise.
vec3 SceneBicubic(vec2 uv, float lod) {
    vec2 size = vec2(textureSize(opaqueScene, int(lod)));
    vec2 st = uv * size - 0.5;
    vec2 i = floor(st);
    vec2 f = st - i;
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0;
    vec2 w1 = (3.0 * f3 - 6.0 * f2 + 4.0) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 g0 = w0 + w1;
    vec2 g1 = 1.0 - g0;
    vec2 p0 = (i - 0.5 + w1 / g0) / size;
    vec2 p1 = (i + 1.5 + w3 / g1) / size;
    return g0.y * (g0.x * textureLod(opaqueScene, p0, lod).rgb +
                   g1.x * textureLod(opaqueScene, vec2(p1.x, p0.y), lod).rgb) +
           g1.y * (g0.x * textureLod(opaqueScene, vec2(p0.x, p1.y), lod).rgb +
                   g1.x * textureLod(opaqueScene, p1, lod).rgb);
}

// What lies behind the glass, blurred by its roughness: the mip the glTF
// sample renderer picks, an IOR near 1 scattering nothing.
vec3 TransmittedScene(vec2 uv, float roughness, float ior) {
    float levels = float(textureQueryLevels(opaqueScene));
    float lod = log2(float(textureSize(opaqueScene, 0).x)) * roughness *
                clamp(ior * 2.0 - 2.0, 0.0, 1.0);
    lod = clamp(lod, 0.0, levels - 1.0);
    float low = floor(lod);
    vec3 a = low > 0.0 ? SceneBicubic(uv, low)
                       : textureLod(opaqueScene, uv, 0.0).rgb;
    if (lod <= low)
        return a;
    return mix(a, SceneBicubic(uv, low + 1.0), lod - low);
}

// What the surface lets through of the background the composite paints later
// (clear color or sky). Blended by min: front faces write [0, 0.4] and back
// faces [0.6, 1], so a front face wins wherever both cover the pixel.
vec4 BackgroundShare(vec3 share) {
    vec3 code = clamp(share, 0.0, 1.0) * 0.4;
    return vec4(gl_FrontFacing ? code : code + 0.6, 1.0);
}

void main() {
    MaterialGPU mat = materials[inMaterialId];

    vec4 albedoSample =
        texture(uTextures[nonuniformEXT(mat.albedoIndex)], inTexCoord,
                inMaterialMipBias);
    float baseAlpha = clamp(albedoSample.a * mat.albedoFactor.a, 0.0, 1.0);
    // Masked glass comes here to be transmitted: kept texels are solid.
    if (mat.alphaCutoff > 0.0) {
        if (baseAlpha < mat.alphaCutoff)
            discard;
        baseAlpha = 1.0;
    }
    if (baseAlpha < 1e-4 && mat.transmission < 1e-3)
        discard;

    vec3 albedoLin =
        DecodeColor(albedoSample.rgb, mat.flags, kMaterialFlagSrgbAlbedo) * inColor * mat.albedoFactor.rgb;
    vec3 emissiveLin =
        DecodeColor(
            texture(uTextures[nonuniformEXT(mat.emissiveIndex)], inTexCoord,
                    inMaterialMipBias)
                .rgb,
            mat.flags, kMaterialFlagSrgbEmissive) *
        mat.emissiveFactor.rgb;

    float roughness;
    float metalness;
    float ao;
    SamplePbrMaps(mat, inTexCoord, roughness, metalness, ao);
    metalness = clamp(metalness, 0.0, 1.0);
    float clearcoat = clamp(mat.clearcoat, 0.0, 1.0);
    float coatRoughness = max(mat.clearcoatRoughness, kMinRoughness);
    float transmission = clamp(
        mat.transmission *
            texture(uTextures[nonuniformEXT(uint(mat.optics.z))], inTexCoord,
                    inMaterialMipBias)
                .r,
        0.0, 1.0);
    float ior = max(mat.ior, 1.0);

    vec3 N = normalize(inWorldNormal);
    vec3 V = normalize(lights.viewPosition.xyz - inWorldPos);
    if (dot(N, V) < 0.0)
        N = -N;

    // What shows through blurs with the material alone: the floor and the
    // specular anti-aliasing below would soften perfectly clear glass.
    float surfaceRoughness =
        clamp((roughness - kMinRoughness) / (1.0 - kMinRoughness), 0.0, 1.0);
    roughness     = FilterRoughness(roughness, N);
    coatRoughness = FilterRoughness(coatRoughness, N);

    vec3 F0 = mix(vec3(mat.optics.x), albedoLin, metalness);
    float NdotV = max(dot(N, V), 0.0);
    vec3 Fr = fresnelSchlick(NdotV, F0);
    float fresnelCoverage = max(Fr.r, max(Fr.g, Fr.b));
    float coatAtten =
        1.0 - clearcoat * fresnelSchlick(NdotV, kDielectricF0).r;
    // Coverage above keeps the uncoated F0: the coat reflects too.
    F0 = CoatedBaseF0(F0, clearcoat);

    // What is transmitted never scatters back as diffuse.
    vec3 diffuseAlbedo = albedoLin * (1.0 - transmission);
    vec3 ambient =
        pub.ambientLight.rgb * pub.ambientLight.a * diffuseAlbedo * 0.25 * ao;
    vec3 lit = ambient * coatAtten;
    if ((mat.flags & kMaterialFlagUnlit) == 0u) {
        // Translucents are not tile-culled (the tiles bound opaque depth);
        // a cheap range test skips the lights that cannot reach them.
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
                    light, inWorldPos, N, V, diffuseAlbedo, roughness, metalness,
                    F0, coatAtten, coatRoughness, clearcoat);
                continue;
            }
            lit += calculateLight(
                int(i), light.positionType.xyz, light.positionType.w,
                light.colorRadius.rgb, light.colorRadius.w, range,
                light.directionInner.xyz, light.directionInner.w,
                light.outerIntensity.x, light.outerIntensity.y, inWorldPos,
                N, V, diffuseAlbedo, roughness, metalness, F0, false,
                coatAtten, energy, coatRoughness, clearcoat);
        }

        lit += calculateIBL(inWorldPos, N, V, diffuseAlbedo, roughness, metalness, F0,
                            coatAtten, ao);
        lit += calculateClearcoatIBL(inWorldPos, N, V, coatRoughness, clearcoat, 1.0);
    }

    vec3 C;
    float alpha;
    if (transmission > 1e-3) {
        vec2 sceneSize = vec2(textureSize(opaqueScene, 0));
        vec2 uv = gl_FragCoord.xy / max(sceneSize, vec2(1.0));
        float path = mat.optics.y * inModelScale;
        if (path > 0.0) {
            // Where the refracted ray leaves the volume, on screen.
            vec3 ray = refract(-V, N, 1.0 / ior);
            vec4 clip = pub.proj * pub.view *
                        vec4(inWorldPos + normalize(ray) * path, 1.0);
            if (clip.w > 0.0)
                uv = clamp(clip.xy / clip.w * 0.5 + 0.5, vec2(0.0), vec2(1.0));
        }
        vec3 tint = mat.attenuation.w > 0.0
                        ? pow(max(mat.attenuation.rgb, vec3(1e-4)),
                              vec3(path / mat.attenuation.w))
                        : mat.attenuation.rgb;
        vec3 throughput = albedoLin * tint * transmission * (1.0 - metalness) *
                          (1.0 - Fr) * coatAtten;
        vec3 through =
            TransmittedScene(uv, surfaceRoughness, ior) * throughput;

        // The background is already fogged by the opaque pass; only this
        // surface's own radiance takes fog.
        // What is transmitted was exposed with the opaque pass already.
        C = PreExpose(ApplyFog(lit, inWorldPos, lights.viewPosition.xyz) +
                          emissiveLin,
                      lights.exposure) +
            through;
        // The background is part of C: compositing any of it again would show
        // it sharp over the refraction. Only the opacity uncovers it.
        alpha = baseAlpha;
        outBackground =
            BackgroundShare(throughput * alpha + vec3(1.0 - alpha));
    } else {
        C = PreExpose(ApplyFog(lit * (1.0 - Fr) + lit * Fr * 2.5,
                               inWorldPos, lights.viewPosition.xyz) +
                          emissiveLin,
                      lights.exposure);
        alpha = clamp(max(baseAlpha, fresnelCoverage * 0.85), 0.0, 1.0);
        outBackground = BackgroundShare(vec3(1.0 - alpha));
    }

    float w = wboitWeight(max(inViewZ, 1e-3), alpha);
    // The front of a glass object hides its inside, which a weighted average
    // would not do: the back faces weigh next to nothing wherever a front one
    // covers the pixel, and alone they still show through cut-outs.
    if (transmission > 1e-3 && !gl_FrontFacing)
        w *= 1e-3;
    // The accumulation target is 16F: a sharp highlight times w overflows.
    C        = min(C, vec3(kMaxHdrRadiance / w));
    outAccum = vec4(C * alpha * w, alpha * w);
    outReveal = alpha;
    vec2 velocity = VelocityFromClip(inCurrClip, inPrevClip);
    outVelocity = velocity * (alpha * w / kVelocityWeight);
}
