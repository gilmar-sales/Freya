#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// Terrain G-buffer: blends up to 8 layers by painted weights. texCoord holds
// height sample coordinates; layer textures tile in world space.

layout (location = 0) in vec3 inPosition;
layout (location = 1) in vec2 inTexCoord;
layout (location = 2) in mat3 inTBN;
layout (location = 5) in vec3 inColor;
layout (location = 6) in vec3 inCurrClip;
layout (location = 8) in vec3 inPrevClip;
layout (location = 7) flat in uint inMaterialId;

layout (location = 0) out vec4 outAlbedo;
layout (location = 1) out vec4 outNormal;
layout (location = 2) out vec4 outPbr;
layout (location = 3) out vec4 outSceneColor;
layout (location = 4) out vec2 outVelocity;

layout (set = 1, binding = 0) uniform sampler2D uTextures[];

#include "Include/material_gpu.inc"
#include "Include/pbr_sample.inc"
#include "Include/gbuffer.inc"
#include "Include/specular_aa.inc"
#include "Include/velocity.inc"

layout (std430, set = 1, binding = 1) readonly buffer MaterialBuffer {
    MaterialGPU materials[];
};

struct TerrainLayer {
    uvec4 textures; // albedo, normal, orm, triplanar
    vec4 tintTile;
    vec4 surface; // roughness, metalness, normal strength, height blend
};

struct TerrainInfo {
    uvec4 info; // resolution, layer count, first weight sample
    vec4 cursor; // world x, z, radius, hardness
    vec4 cursorColor; // rgb, visible
    vec4 appearance; // anti tiling, macro variation
    TerrainLayer layers[8];
};

// Must match C++ TerrainGpu (Freya/Terrain/Terrain.cpp).
layout (std430, set = 1, binding = 2) readonly buffer TerrainBuffer {
    TerrainInfo terrains[8];
    uvec2 weights[];
};

void SampleWeights(uint slot, out float w[8]) {
    uint res = terrains[slot].info.x;
    uint first = terrains[slot].info.z;
    vec2 p = clamp(inTexCoord, vec2(0.0), vec2(float(res - 1u)));
    uvec2 i = min(uvec2(p), uvec2(res - 2u));
    vec2 f = p - vec2(i);
    vec4 lo = vec4(0.0);
    vec4 hi = vec4(0.0);
    for (uint c = 0u; c < 4u; ++c) {
        uvec2 o = uvec2(c & 1u, c >> 1u);
        float k = (o.x == 1u ? f.x : 1.0 - f.x) *
                  (o.y == 1u ? f.y : 1.0 - f.y);
        uvec2 s = i + o;
        uvec2 packed = weights[first + s.y * res + s.x];
        lo += unpackUnorm4x8(packed.x) * k;
        hi += unpackUnorm4x8(packed.y) * k;
    }
    for (int l = 0; l < 4; ++l) {
        w[l] = lo[l];
        w[l + 4] = hi[l];
    }
}

float Hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float ValueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(Hash21(i), Hash21(i + vec2(1.0, 0.0)), f.x),
               mix(Hash21(i + vec2(0.0, 1.0)), Hash21(i + vec2(1.0)), f.x),
               f.y);
}

vec4 Sample(uint index, vec2 uv, vec2 dx, vec2 dy) {
    float bias = exp2(inMaterialMipBias);
    return textureGrad(uTextures[nonuniformEXT(index)], uv, dx * bias,
                       dy * bias);
}

// A second, rotated and larger sample mixed by noise breaks the repetition.
vec4 SampleTiled(uint index, vec2 uv, vec2 dx, vec2 dy, float mixing) {
    vec4 a = Sample(index, uv, dx, dy);
    if (mixing <= 0.01)
        return a;
    mat2 turn = mat2(0.0, 0.31, -0.31, 0.0);
    vec4 b = Sample(index, turn * uv + 0.37, turn * dx, turn * dy);
    return mix(a, b, mixing);
}

void main() {
    MaterialGPU mat = materials[inMaterialId];
    uint slot = uint(mat.roughMetal.x + 0.5);

    vec3 geometric = normalize(inTBN[2]);
    if (!gl_FrontFacing)
        geometric = -geometric;

    vec3 dpdx = dFdx(inPosition);
    vec3 dpdy = dFdy(inPosition);

    float w[8];
    SampleWeights(slot, w);

    uint count = max(terrains[slot].info.y, 1u);
    float antiTiling = terrains[slot].appearance.x;
    float mixing =
        antiTiling * smoothstep(0.3, 0.7, ValueNoise(inPosition.xz * 0.07));

    vec3 axis = pow(abs(geometric), vec3(4.0));
    axis /= max(axis.x + axis.y + axis.z, 1e-4);

    vec3 color[8];
    float score[8];
    float best = 0.0;
    for (uint l = 0u; l < count; ++l) {
        score[l] = 0.0;
        color[l] = vec3(1.0);
        if (w[l] <= 0.002)
            continue;
        TerrainLayer layer = terrains[slot].layers[l];
        float scale = 1.0 / layer.tintTile.w;
        uint albedo = layer.textures.x;
        vec3 sampled = vec3(1.0);
        if (albedo != kBindlessWhiteTexture) {
            sampled = SampleTiled(albedo, inPosition.xz * scale,
                                  dpdx.xz * scale, dpdy.xz * scale, mixing)
                          .rgb;
            if ((layer.textures.w & 1u) != 0u && axis.y < 0.98) {
                vec3 side = SampleTiled(albedo, inPosition.zy * scale,
                                        dpdx.zy * scale, dpdy.zy * scale,
                                        mixing)
                                .rgb;
                vec3 front = SampleTiled(albedo, inPosition.xy * scale,
                                         dpdx.xy * scale, dpdy.xy * scale,
                                         mixing)
                                 .rgb;
                sampled = sampled * axis.y + side * axis.x + front * axis.z;
            }
        }
        color[l] = sampled;
        // Heights are read from the encoded values, however they were sampled.
        vec3 encoded = (layer.textures.w & 2u) != 0u
            ? pow(sampled, vec3(1.0 / 2.2))
            : sampled;
        float height = dot(encoded, vec3(0.299, 0.587, 0.114));
        score[l] = w[l] + height * layer.surface.w;
        best = max(best, score[l]);
    }

    vec3 albedoLin = vec3(0.0);
    vec2 bump = vec2(0.0);
    float roughness = 0.0;
    float metalness = 0.0;
    float ao = 0.0;
    float total = 0.0;
    for (uint l = 0u; l < count; ++l) {
        if (w[l] <= 0.002)
            continue;
        TerrainLayer layer = terrains[slot].layers[l];
        // Height blend: only the layers near the highest score remain.
        float blend = max(score[l] - (best - 0.2), 0.0) * w[l];
        if (blend <= 0.0)
            continue;
        float scale = 1.0 / layer.tintTile.w;
        vec2 uv = inPosition.xz * scale;
        vec2 dx = dpdx.xz * scale;
        vec2 dy = dpdy.xz * scale;

        // Bit 1: the sampler already decoded the albedo from sRGB.
        vec3 decoded = (layer.textures.w & 2u) != 0u ? color[l]
                                                     : srgbToLinear(color[l]);
        albedoLin += decoded * layer.tintTile.rgb * blend;

        if (layer.textures.y != kBindlessWhiteTexture) {
            vec2 n = Sample(layer.textures.y, uv, dx, dy).xy * 2.0 - 1.0;
            bump += n * layer.surface.z * blend;
        }
        vec3 orm = vec3(1.0);
        if (layer.textures.z != kBindlessWhiteTexture)
            orm = Sample(layer.textures.z, uv, dx, dy).rgb;
        ao += orm.r * blend;
        roughness += orm.g * layer.surface.x * blend;
        metalness += orm.b * layer.surface.y * blend;
        total += blend;
    }
    if (total > 0.0) {
        float inv = 1.0 / total;
        albedoLin *= inv;
        bump *= inv;
        roughness *= inv;
        metalness *= inv;
        ao *= inv;
    } else {
        albedoLin = vec3(0.5);
        roughness = 0.9;
        ao = 1.0;
    }

    float macro = ValueNoise(inPosition.xz * 0.013) - 0.5;
    albedoLin *= 1.0 + macro * 2.0 * terrains[slot].appearance.y;
    albedoLin *= inColor;

    // Detail normal over the geometric one (XZ projection).
    vec3 worldNormal = normalize(geometric + vec3(bump.x, 0.0, -bump.y));

    outAlbedo = vec4(albedoLin, float(inMaterialId & 255u) / 255.0);
    roughness   = FilterRoughness(max(roughness, kMinRoughness), worldNormal);
    outNormal   = GBufferPackNormal(worldNormal, roughness,
                                  kGBufferVariantNone,
                                  kGBufferFlagReceiveShadow);
    outPbr = GBufferPackPbr(metalness, ao);

    vec3 emissive = vec3(0.0);
    vec4 cursorColor = terrains[slot].cursorColor;
    if (cursorColor.a > 0.5) {
        vec4 cursor = terrains[slot].cursor;
        float d = distance(inPosition.xz, cursor.xy);
        float width = max(fwidth(d) * 1.5, cursor.z * 0.01);
        float rim = 1.0 - smoothstep(0.0, width, abs(d - cursor.z));
        float core =
            1.0 - smoothstep(0.0, width, abs(d - cursor.z * cursor.w));
        float fill = 1.0 - smoothstep(cursor.z - width, cursor.z, d);
        emissive = cursorColor.rgb *
                   (rim + core * 0.35 * step(0.01, cursor.w) + fill * 0.04);
    }
    outSceneColor = vec4(emissive, 0.0);
    outVelocity = VelocityFromClip(inCurrClip, inPrevClip);
}
