#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 0) uniform ProjectionUniformBuffer {
    mat4 view;
    mat4 proj;
    vec4 ambientLight;
    vec4 _pad0;
    vec4 _pad1;
    vec4 _pad2;
    mat4 invViewProjection;
    mat4 prevViewProjection;
    mat4 unjitteredViewProjection; // current, without upscaler jitter
    vec4 renderParams; // x: texture mip LOD bias (upscaler)
    vec4 windParams;   // xy wind direction (XZ), z strength, w gust strength
    vec4 windOffset;   // xy gust travel, zw the same one frame ago
    vec4 windExtra;    // x gust size, y turbulence, z clock, w clock - 1 frame
} pub;

#include "Include/wind.inc"

layout(std430, set = 3, binding = 0) readonly buffer BoneBuffer {
    mat4 bones[];
};
layout(std430, set = 3, binding = 1) readonly buffer PrevBoneBuffer {
    mat4 prevBones[];
};

layout (location = 0) in vec3 inPosition;
layout (location = 1) in vec3 inColor;
layout (location = 2) in vec3 inNormal;
layout (location = 4) in vec2 inTexCoord;
layout (location = 5) in mat4 inModel;
layout (location = 9) in mat4 inPrevModel;
layout (location = 13) in uvec4 inInstanceIds;
layout (location = 14) in uvec4 inJoints;
layout (location = 15) in vec4 inWeights;

layout (location = 0) out vec3 outWorldPos;
layout (location = 1) out vec2 outTexCoord;
layout (location = 2) out vec3 outColor;
layout (location = 3) flat out uint outMaterialId;
layout (location = 4) out float outViewZ;
layout (location = 5) out vec3 outWorldNormal;
layout (location = 10) flat out float outMaterialMipBias;
// Mean scale of the instance: the material thickness is in mesh units.
layout (location = 8) flat out float outModelScale;
// Clip xyw at the current and previous frame, scaled by the render size (the
// same convention as gbuffer.vert); the fragment shader divides per pixel.
layout (location = 6) out vec3 outCurrClip;
layout (location = 7) out vec3 outPrevClip;

const uint kNoSkin = 0xFFFFFFFFu;

void skinPositionNormal(uint boneOffset, out vec3 pos, out vec3 nrm,
                        out vec3 prevPos)
{
    if (boneOffset == kNoSkin) {
        pos = inPosition;
        nrm = inNormal;
        prevPos = inPosition;
        return;
    }

    mat4 skin = mat4(0.0);
    mat4 prevSkin = mat4(0.0);
    for (int i = 0; i < 4; ++i) {
        float w = inWeights[i];
        if (w <= 0.0)
            continue;
        uint ji = boneOffset + inJoints[i];
        skin += bones[ji] * w;
        prevSkin += prevBones[ji] * w;
    }
    pos = (skin * vec4(inPosition, 1.0)).xyz;
    prevPos = (prevSkin * vec4(inPosition, 1.0)).xyz;
    nrm = normalize(mat3(skin) * inNormal);
}

void main() {
    // Foliage weights are only meaningful for rigid instances; bone weights
    // of a skinned instance go through the unanalysed path.
    vec4 rigidWeights = inInstanceIds.w == kNoSkin ? inWeights : vec4(0.0);
    vec3 localPos;
    vec3 localN;
    vec3 prevLocalPos;
    skinPositionNormal(inInstanceIds.w, localPos, localN, prevLocalPos);

    vec4 worldPos = inModel * vec4(localPos, 1.0);
    vec4 prevWorldPos = inPrevModel * vec4(prevLocalPos, 1.0);
    // Foliage wind, as in gbuffer.vert.
    worldPos.xyz = windDisplace(worldPos.xyz, inModel[3].xyz,
                                inInstanceIds.z, pub.windParams,
                                pub.windOffset.xy, pub.windExtra,
                                pub.windExtra.z, rigidWeights);
    prevWorldPos.xyz = windDisplace(prevWorldPos.xyz, inPrevModel[3].xyz,
                                    inInstanceIds.z, pub.windParams,
                                    pub.windOffset.zw, pub.windExtra,
                                    pub.windExtra.w, rigidWeights);
    gl_Position = pub.proj * pub.view * worldPos;
    outWorldPos = worldPos.xyz;
    outTexCoord = inTexCoord;
    outColor = inColor;
    outMaterialId = inInstanceIds.x;
    outViewZ = abs((pub.view * worldPos).z);
    outMaterialMipBias = pub.renderParams.x;

    // Same flavour rule as gbuffer.vert: renderParams.y = 1 keeps the
    // upscaler jitter (FSR cancels it), 0 removes it (XeSS).
    vec4 currClip = pub.renderParams.y > 0.5
                        ? pub.proj * pub.view * worldPos
                        : pub.unjitteredViewProjection * worldPos;
    vec4 prevClip = pub.prevViewProjection * prevWorldPos;
    vec2 renderSize = pub.renderParams.zw;
    outCurrClip = vec3(currClip.xy * renderSize, currClip.w);
    outPrevClip = vec3(prevClip.xy * renderSize, prevClip.w);

    mat3 normalMat = mat3(inModel);
    outModelScale = (length(normalMat[0]) + length(normalMat[1]) +
                     length(normalMat[2])) / 3.0;
    outWorldNormal = normalize(normalMat * localN);
}
