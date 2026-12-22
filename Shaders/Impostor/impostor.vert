#version 450
#extension GL_GOOGLE_include_directive : require

// One quad per impostored instance, in the plane of the baked frame closest
// to the view direction. No vertex buffers.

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
    mat4 unjitteredViewProjection;
    vec4 renderParams;
} pub;

#include "Include/impostor.inc"

struct InstanceTransform {
    mat4 model;
    mat4 prevModel;
    uint materialId;
    uint entityId;
    uint flags;
    uint boneOffset;
};

layout(std430, set = 2, binding = 0) readonly buffer ImpostorBuffer {
    ImpostorInfo impostors[];
};
layout(std430, set = 2, binding = 1) readonly buffer SurvivorBuffer {
    uvec2 survivors[]; // instance, impostor
};
layout(std430, set = 2, binding = 2) readonly buffer TransformBuffer {
    InstanceTransform transforms[];
};

layout (location = 0) out vec2 outTexCoord;
// Clip positions of the quad plane and of the frame direction, so the
// fragment can move along it by the baked depth.
layout (location = 1) out vec4 outPlaneClip;
layout (location = 2) flat out vec4 outDirClip;
layout (location = 3) out vec3 outCurrPlane;  // clip xyw, velocity flavour
layout (location = 4) flat out vec3 outCurrDir;
layout (location = 5) out vec3 outPrevPlane;
layout (location = 6) flat out vec3 outPrevDir;
layout (location = 7) flat out uint outMaterialId;
layout (location = 8) flat out uvec3 outTextures;
layout (location = 9) flat out float outRadius;
layout (location = 10) flat out float outMipBias;
layout (location = 11) flat out mat3 outNormalMatrix;

void main() {
    const vec2 corners[6] = vec2[](
        vec2(-1, -1), vec2(1, -1), vec2(1, 1),
        vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

    uvec2 survivor = survivors[gl_InstanceIndex];
    InstanceTransform t = transforms[survivor.x];
    ImpostorInfo imp = impostors[survivor.y];
    bool hemisphere = imp.params.x != 0u;
    float grid = float(imp.textures.w);

    vec3 worldCentre = (t.model * vec4(imp.sphere.xyz, 1.0)).xyz;
    vec3 camera = -(transpose(mat3(pub.view)) * pub.view[3].xyz);
    mat3 toObject = inverse(mat3(t.model));
    vec3 viewDir = normalize(toObject * (camera - worldCentre));

    vec2 cell = floor(ImpostorEncodeDirection(viewDir, hemisphere) *
                          (grid - 1.0) + 0.5);
    vec3 dir = ImpostorDecodeDirection(cell / (grid - 1.0), hemisphere);
    vec3 right, up;
    ImpostorFrameBasis(dir, right, up);

    vec2 corner = corners[gl_VertexIndex];
    vec3 local = imp.sphere.xyz +
                 (right * corner.x + up * corner.y) * imp.aabbMax.w;

    mat4 viewProj = pub.proj * pub.view;
    outPlaneClip = viewProj * (t.model * vec4(local, 1.0));
    outDirClip = viewProj * (t.model * vec4(dir, 0.0));
    gl_Position = outPlaneClip;

    // Same velocity flavour and scale as gbuffer.vert.
    mat4 currViewProj = pub.renderParams.y > 0.5
                            ? viewProj
                            : pub.unjitteredViewProjection;
    vec4 currPlane = currViewProj * (t.model * vec4(local, 1.0));
    vec4 currDir = currViewProj * (t.model * vec4(dir, 0.0));
    vec4 prevPlane = pub.prevViewProjection * (t.prevModel * vec4(local, 1.0));
    vec4 prevDir = pub.prevViewProjection * (t.prevModel * vec4(dir, 0.0));
    vec2 renderSize = pub.renderParams.zw;
    outCurrPlane = vec3(currPlane.xy * renderSize, currPlane.w);
    outCurrDir = vec3(currDir.xy * renderSize, currDir.w);
    outPrevPlane = vec3(prevPlane.xy * renderSize, prevPlane.w);
    outPrevDir = vec3(prevDir.xy * renderSize, prevDir.w);

    outTexCoord = (cell + vec2(corner.x, -corner.y) * 0.5 + 0.5) / grid;
    outMaterialId = t.materialId;
    outTextures = imp.textures.xyz;
    outRadius = imp.sphere.w;
    outMipBias = pub.renderParams.x;
    outNormalMatrix = transpose(toObject);
}
