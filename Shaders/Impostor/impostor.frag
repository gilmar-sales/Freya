#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// Writes a baked impostor frame into the G-buffer, depth included.

layout (location = 0) in vec2 inTexCoord;
layout (location = 1) in vec4 inPlaneClip;
layout (location = 2) flat in vec4 inDirClip;
layout (location = 3) in vec3 inCurrPlane;
layout (location = 4) flat in vec3 inCurrDir;
layout (location = 5) in vec3 inPrevPlane;
layout (location = 6) flat in vec3 inPrevDir;
layout (location = 7) flat in uint inMaterialId;
layout (location = 8) flat in uvec3 inTextures;
layout (location = 9) flat in float inRadius;
layout (location = 10) flat in float inMipBias;
layout (location = 11) flat in mat3 inNormalMatrix;

layout (location = 0) out vec4 outAlbedo;
layout (location = 1) out vec4 outNormal;
layout (location = 2) out vec2 outPbr;
layout (location = 3) out vec4 outSceneColor;
layout (location = 4) out vec2 outVelocity;

layout (set = 1, binding = 0) uniform sampler2D uTextures[];

#include "Include/material_gpu.inc"
#include "Include/gbuffer.inc"
#include "Include/velocity.inc"

layout (std430, set = 1, binding = 1) readonly buffer MaterialBuffer {
    MaterialGPU materials[];
};

// Exact inverse of the curve the baker encodes with.
vec3 decodeSrgb(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)),
               step(vec3(0.04045), c));
}

void main() {
    vec4 albedo = texture(uTextures[nonuniformEXT(inTextures.x)], inTexCoord,
                          inMipBias);
    if (albedo.a < 0.5)
        discard;
    vec4 normalDepth = texture(uTextures[nonuniformEXT(inTextures.y)],
                               inTexCoord, inMipBias);
    vec3 orm = texture(uTextures[nonuniformEXT(inTextures.z)], inTexCoord,
                       inMipBias).rgb;

    // Depth 0 is at centre + dir * radius, 1 at centre - dir * radius.
    float offset = inRadius * (1.0 - 2.0 * normalDepth.a);
    vec4 clip = inPlaneClip + inDirClip * offset;
    gl_FragDepth = clamp(clip.z / clip.w, 0.0, 1.0);

    vec3 normal = normalize(inNormalMatrix * (normalDepth.rgb * 2.0 - 1.0));

    uint materialFlags = materials[inMaterialId].flags;
    uint flags = kGBufferFlagNone;
    if ((materialFlags & kMaterialFlagUnlit) != 0u)
        flags = kGBufferFlagUnlit;
    else if ((materialFlags & kMaterialFlagReceiveShadow) != 0u)
        flags = kGBufferFlagReceiveShadow;

    outAlbedo = vec4(decodeSrgb(albedo.rgb),
                     float(inMaterialId & 255u) / 255.0);
    outNormal = GBufferPackNormal(normal, orm.r, kGBufferVariantNone, flags);
    outPbr = GBufferPackPbr(orm.g, orm.b);
    outSceneColor = vec4(0.0);
    outVelocity = VelocityFromClip(inCurrPlane + inCurrDir * offset,
                                   inPrevPlane + inPrevDir * offset);
}
