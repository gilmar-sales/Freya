#version 450

// Impostor atlas bake: one orthographic view per viewport.

layout (push_constant) uniform BakePush {
    mat4 mvp;
    vec4 normalColumns[3]; // object-space transform of normals
    uint materialId;
} push;

layout (location = 0) in vec3 inPosition;
layout (location = 1) in vec3 inColor;
layout (location = 2) in vec3 inNormal;
layout (location = 3) in vec4 inTangent; // w = bitangent sign
layout (location = 4) in vec2 inTexCoord;

layout (location = 0) out vec2 outTexCoord;
layout (location = 1) out vec3 outColor;
layout (location = 2) out mat3 outTBN;
layout (location = 10) flat out float outMaterialMipBias;

void main() {
    gl_Position = push.mvp * vec4(inPosition, 1.0);
    outTexCoord = inTexCoord;
    outColor = inColor;
    outMaterialMipBias = 0.0;

    mat3 normalMatrix = mat3(push.normalColumns[0].xyz,
                             push.normalColumns[1].xyz,
                             push.normalColumns[2].xyz);
    vec3 N = normalize(normalMatrix * inNormal);
    vec3 T = normalMatrix * inTangent.xyz;
    T = T - N * dot(N, T);
    // Meshes without tangents must not produce NaNs.
    T = dot(T, T) > 1e-10 ? normalize(T) : vec3(0.0);
    outTBN = mat3(T, cross(N, T) * inTangent.w, N);
}
