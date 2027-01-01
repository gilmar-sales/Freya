#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout (location = 0) in vec3 inPosition;
layout (location = 1) in vec2 inTexCoord;
layout (location = 2) in mat3 inTBN;
layout (location = 5) in vec3 inColor;
layout (location = 6) in vec3 inCurrClip;
layout (location = 8) in vec3 inPrevClip;
layout (location = 7) flat in uint inMaterialId;

layout (location = 0) out vec4 outAlbedo;     // RGB albedo (gamma), A matID
layout (location = 1) out vec4 outNormal;     // oct normal, rough|variant, flags
layout (location = 2) out vec4 outPbr;        // R metal, G AO | coat, B F0
layout (location = 3) out vec4 outSceneColor; // HDR emissive (alpha unused)
layout (location = 4) out vec2 outVelocity;   // pixel motion (render target)

layout (set = 1, binding = 0) uniform sampler2D uTextures[];

#include "Include/material_gpu.inc"
#include "Include/pbr_sample.inc"
#include "Include/gbuffer.inc"
#include "Include/specular_aa.inc"
#include "Include/velocity.inc"

layout (std430, set = 1, binding = 1) readonly buffer MaterialBuffer {
    MaterialGPU materials[];
};

void main() {
    MaterialGPU mat = materials[inMaterialId];

    if (mat.alphaMode == 2u)
        discard;

    vec4 albedoSample = SampleBindless(mat.albedoIndex, inTexCoord);
    float alpha = albedoSample.a * mat.albedoFactor.a;
    if ((mat.alphaMode == 1u || mat.alphaCutoff > 0.0) &&
        alpha < mat.alphaCutoff)
        discard;
    if (BottomFadeDiscards(mat.optics.w, inTexCoord))
        discard;

    vec3 worldNormal;
    float mapVariance = 0.0;
    if (mat.normalIndex == kBindlessWhiteTexture) {
        worldNormal = normalize(inTBN[2]);
    } else {
        vec3 sampled = SampleBindless(mat.normalIndex, inTexCoord).rgb;
        vec3 tangentNormal = UnpackTangentNormal(sampled, mat.flags);
        worldNormal = normalize(inTBN * tangentNormal);
        // Only a minified sample has lost normals to the mips; BC5 rebuilds
        // z and keeps no length to tell.
        if ((mat.flags & kMaterialFlagTwoChannelNormal) == 0u) {
            float lod = textureQueryLod(
                uTextures[nonuniformEXT(mat.normalIndex)], inTexCoord).y;
            mapVariance = NormalMapVariance(tangentNormal) *
                          clamp(lod, 0.0, 1.0);
        }
    }
    if (!gl_FrontFacing)
        worldNormal = -worldNormal;

    vec3 albedoLin =
        DecodeColor(albedoSample.rgb, mat.flags, kMaterialFlagSrgbAlbedo) * inColor *
        mat.albedoFactor.rgb;

    // A = material ID (0–255); PostProcess BindMaterial reads this channel.
    outAlbedo = vec4(albedoLin, float(inMaterialId & 255u) / 255.0);

    uint flags = kGBufferFlagNone;
    if ((mat.flags & kMaterialFlagUnlit) != 0u)
        flags = kGBufferFlagUnlit;
    else if ((mat.flags & kMaterialFlagReceiveShadow) != 0u)
        flags = kGBufferFlagReceiveShadow;

    float roughness;
    float metalness;
    float ao;
    SamplePbrMaps(mat, inTexCoord, roughness, metalness, ao);
    roughness = FilterRoughness(roughness, worldNormal, mapVariance);
    float clearcoat = clamp(mat.clearcoat, 0.0, 1.0);
    if (clearcoat > 1e-3) {
        outNormal = GBufferPackNormal(worldNormal, roughness,
                                      kGBufferVariantCoat, flags);
        outPbr = GBufferPackPbrCoat(
            metalness, clearcoat,
            FilterRoughness(max(mat.clearcoatRoughness, kMinRoughness),
                            worldNormal, mapVariance),
            mat.optics.x);
    } else {
        outNormal = GBufferPackNormal(worldNormal, roughness,
                                      kGBufferVariantNone, flags);
        outPbr = GBufferPackPbr(metalness, ao, mat.optics.x);
    }

    outSceneColor =
        vec4(SampleEmissive(mat, inTexCoord) * kEmissiveIntensity, 0.0);
    outVelocity = VelocityFromClip(inCurrClip, inPrevClip);
}
