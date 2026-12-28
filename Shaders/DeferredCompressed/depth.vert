#version 450
#extension GL_GOOGLE_include_directive : require

// Must match gbuffer.vert gl_Position exactly (same wind call, same ops).
invariant gl_Position;

layout(binding = 0) uniform ProjectionUniformBuffer {
    mat4 view;
    mat4 proj;
    vec4 ambientLight;
    vec4 _pad0;
    vec4 _pad1;
    vec4 _pad2;
    mat4 invViewProjection;
    mat4 prevViewProjection;
    mat4 unjitteredViewProjection; // unused here, keeps the std140 layout
    vec4 renderParams;             // unused here, keeps the std140 layout
    vec4 windParams;
    vec4 windOffset;
    vec4 windExtra;
} pub;

#include "Include/wind.inc"

layout(std430, set = 2, binding = 0) readonly buffer BoneBuffer {
    mat4 bones[];
};
layout(std430, set = 2, binding = 1) readonly buffer PrevBoneBuffer {
    mat4 prevBones[];
};

layout (location = 0) in vec3 inPosition;
layout (location = 4) in vec2 inTexCoord;
layout (location = 5) in mat4 inModel;
layout (location = 13) in uvec4 inInstanceIds;
layout (location = 14) in uvec4 inJoints;
layout (location = 15) in vec4 inWeights;

// Alpha-masked materials are tested in depth.frag.
layout (location = 0) out vec2 outTexCoord;
layout (location = 1) flat out uint outMaterialId;

const uint kNoSkin = 0xFFFFFFFFu;

// Must match gbuffer.vert position skinning exactly (same ops / order) so the
// depth prepass and G-buffer produce bit-identical clip depths.
vec3 skinPosition(uint boneOffset)
{
    if (boneOffset == kNoSkin)
        return inPosition;

    mat4 skin = mat4(0.0);
    for (int i = 0; i < 4; ++i) {
        float w = inWeights[i];
        if (w <= 0.0)
            continue;
        skin += bones[boneOffset + inJoints[i]] * w;
    }
    return (skin * vec4(inPosition, 1.0)).xyz;
}

void main() {
    // Foliage weights are only meaningful for rigid instances; bone weights
    // of a skinned instance go through the unanalysed path.
    vec4 rigidWeights = inInstanceIds.w == kNoSkin ? inWeights : vec4(0.0);
    vec3 localPos = skinPosition(inInstanceIds.w);
    vec4 worldPos = inModel * vec4(localPos, 1.0);
    worldPos.xyz = windDisplace(worldPos.xyz, inModel[3].xyz,
                                inInstanceIds.z, pub.windParams,
                                pub.windOffset.xy, pub.windExtra,
                                pub.windExtra.z, rigidWeights);
    gl_Position = pub.proj * pub.view * worldPos;
    outTexCoord = inTexCoord;
    outMaterialId = inInstanceIds.x;
}
