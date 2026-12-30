#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// Material inputs only, no lighting. Channel layout: ImpostorAtlas.

layout (push_constant) uniform BakePush {
    mat4 mvp;
    vec4 normalColumns[3];
    uint materialId;
} push;

layout (location = 0) in vec2 inTexCoord;
layout (location = 1) in vec3 inColor;
layout (location = 2) in mat3 inTBN;

layout (location = 0) out vec4 outAlbedo;      // sRGB albedo, coverage
layout (location = 1) out vec4 outNormalDepth; // object normal, depth
layout (location = 2) out vec4 outMaterial;    // roughness, metalness, AO

layout (set = 0, binding = 0) uniform sampler2D uTextures[];

#include "Include/material_gpu.inc"
#include "Include/pbr_sample.inc"

layout (std430, set = 0, binding = 1) readonly buffer MaterialBuffer {
    MaterialGPU materials[];
};

// Exact sRGB curve, as the albedo G-buffer target encodes in hardware.
// (linearToSrgb in pbr_common.inc is the 2.2 approximation.)
vec3 encodeSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055,
               step(vec3(0.0031308), c));
}

void main() {
    MaterialGPU mat = materials[push.materialId];

    if (mat.alphaMode == 2u)
        discard;

    vec4 albedoSample = SampleBindless(mat.albedoIndex, inTexCoord);
    float alpha = albedoSample.a * mat.albedoFactor.a;
    if ((mat.alphaMode == 1u || mat.alphaCutoff > 0.0) &&
        alpha < mat.alphaCutoff)
        discard;

    vec3 normal = inTBN[2];
    if (mat.normalIndex != kBindlessWhiteTexture &&
        dot(inTBN[0], inTBN[0]) > 0.0) {
        vec3 sampled = SampleBindless(mat.normalIndex, inTexCoord).rgb;
        normal = inTBN * UnpackTangentNormal(sampled, mat.flags);
    }
    normal = normalize(normal);
    if (!gl_FrontFacing)
        normal = -normal;

    vec3 albedoLin = DecodeColor(albedoSample.rgb, mat.flags, kMaterialFlagSrgbAlbedo) * inColor *
                     mat.albedoFactor.rgb;

    float roughness;
    float metalness;
    float ao;
    SamplePbrMaps(mat, inTexCoord, roughness, metalness, ao);

    outAlbedo = vec4(encodeSrgb(clamp(albedoLin, 0.0, 1.0)), 1.0);
    // The projection is orthographic, so window depth is linear.
    outNormalDepth = vec4(normal * 0.5 + 0.5, gl_FragCoord.z);
    outMaterial = vec4(roughness, metalness, ao, 1.0);
}
