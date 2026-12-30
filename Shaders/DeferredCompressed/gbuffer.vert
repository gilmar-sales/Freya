#version 450
#extension GL_GOOGLE_include_directive : require

// depth.vert computes gl_Position with the same wind call and operation
// order; keep both in step, or the depth-equal G-buffer pass breaks.
invariant gl_Position;

layout(binding = 0) uniform ProjectionUniformBuffer {
    mat4 view;
    mat4 proj;
    vec4 ambientLight;
    // Match C++ alignas(64) padding before invViewProjection.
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

layout(std430, set = 2, binding = 0) readonly buffer BoneBuffer {
    mat4 bones[];
};
layout(std430, set = 2, binding = 1) readonly buffer PrevBoneBuffer {
    mat4 prevBones[];
};

layout (location = 0) in vec3 inPosition;
layout (location = 1) in vec3 inColor;
layout (location = 2) in vec3 inNormal;
layout (location = 3) in vec4 inTangent; // w = bitangent sign
layout (location = 4) in vec2 inTexCoord;
layout (location = 5) in mat4 inModel;
layout (location = 9) in mat4 inPrevModel;
layout (location = 13) in uvec4 inInstanceIds; // mat, entity, flags, boneOffset
layout (location = 14) in uvec4 inJoints;
layout (location = 15) in vec4 inWeights;

layout (location = 0) out vec3 outPosition;
layout (location = 1) out vec2 outTexCoord;
layout (location = 2) out mat3 outTBN;
layout (location = 5) out vec3 outColor;
layout (location = 6) out vec3 outCurrClip; // current clip xyw
layout (location = 8) out vec3 outPrevClip; // previous-frame clip xyw
layout (location = 7) flat out uint outMaterialId;
layout (location = 10) flat out float outMaterialMipBias;

const uint kNoSkin = 0xFFFFFFFFu;

void skinPositionNormalTangent(uint boneOffset, out vec3 pos, out vec3 nrm,
                               out vec3 tan, out vec3 prevPos)
{
    if (boneOffset == kNoSkin) {
        pos = inPosition;
        nrm = inNormal;
        tan = inTangent.xyz;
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
    tan = normalize(mat3(skin) * inTangent.xyz);
}

void main() {
    // Foliage weights are only meaningful for rigid instances; bone weights
    // of a skinned instance go through the unanalysed path.
    vec4 rigidWeights = inInstanceIds.w == kNoSkin ? inWeights : vec4(0.0);
    uint boneOffset = inInstanceIds.w;
    vec3 localPos;
    vec3 localN;
    vec3 localT;
    vec3 prevLocalPos;
    skinPositionNormalTangent(boneOffset, localPos, localN, localT, prevLocalPos);

    vec4 worldPos = inModel * vec4(localPos, 1.0);
    vec4 prevWorldPos = inPrevModel * vec4(prevLocalPos, 1.0);
    // Foliage wind (wind.inc). Identity for instances without weight. The
    // previous position uses last frame's gust offset and clock, so static
    // batches (prevModel == model) still get motion vectors from the wind.
    worldPos.xyz = windDisplace(worldPos.xyz, inModel[3].xyz,
                                inInstanceIds.z, pub.windParams,
                                pub.windOffset.xy, pub.windExtra,
                                pub.windExtra.z, rigidWeights);
    prevWorldPos.xyz = windDisplace(prevWorldPos.xyz, inPrevModel[3].xyz,
                                    inInstanceIds.z, pub.windParams,
                                    pub.windOffset.zw, pub.windExtra,
                                    pub.windExtra.w, rigidWeights);
    gl_Position = pub.proj * pub.view * worldPos;
    outPosition = worldPos.xyz;
    outTexCoord = inTexCoord;
    outColor = inColor;
    outMaterialId = inInstanceIds.x;

    // Motion from the current and previous view-projections. renderParams.y
    // selects the flavour: 1 = with the upscaler's jitter (FSR cancels it),
    // 0 = without (XeSS). The CPU sends the previous matrix of the same
    // flavour. Clip xyw go to the fragment shader, which divides per pixel
    // (see Include/velocity.inc); a per-vertex divide breaks across the near
    // plane.
    // xy are scaled by the render size, so the fragment velocity comes out in
    // pixels of the render target. The scale is constant over the frame, so
    // the interpolation stays exact.
    vec4 currClip = pub.renderParams.y > 0.5
                        ? pub.proj * pub.view * worldPos
                        : pub.unjitteredViewProjection * worldPos;
    vec4 prevClip = pub.prevViewProjection * prevWorldPos;
    vec2 renderSize = pub.renderParams.zw;
    outCurrClip = vec3(currClip.xy * renderSize, currClip.w);
    outMaterialMipBias = pub.renderParams.x;
    outPrevClip = vec3(prevClip.xy * renderSize, prevClip.w);

    vec3 T = normalize(vec3(inModel * vec4(localT, 0.0)));
    vec3 N = normalize(vec3(inModel * vec4(localN, 0.0)));
    T = normalize(T - N * dot(N, T));
    vec3 B = cross(N, T) * inTangent.w;

    // A mirrored instance flips the winding, so its front shows up as a back
    // face and the fragment shaders negate the normal; negating the basis
    // here cancels that. The bitangent is mirrored too.
    float mirror = determinant(mat3(inModel)) < 0.0 ? -1.0 : 1.0;
    outTBN = mat3(T, B * mirror, N) * mirror;
}
