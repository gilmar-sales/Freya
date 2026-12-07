#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_ARB_shader_draw_parameters : require

// Renders one caster into one VSM level (a sun clipmap level or a mip of a
// spot / point view). Each indirect draw has a record (gl_DrawIDARB) with
// its level and the rect of dirty pages it may touch; clip distances keep
// rasterization inside that rect, so a large caster only costs fragments
// where pages actually need re-rendering. A level whose virtual size is
// smaller than the 8192^2 viewport is mapped onto its top-left corner.

#include "Include/vsm.inc"

layout(std140, set = 2, binding = 0) uniform VsmBuffer
{
    VSM_UNIFORM_BODY
}
vsm;

layout(std430, set = 2, binding = 17) readonly buffer VsmLevels
{
    VsmLevel vsmLevels[];
};

layout(std430, set = 2, binding = 16) readonly buffer DrawRecordBuffer
{
    uvec4 drawRecords[];
};

layout(std430, set = 0, binding = 0) readonly buffer BoneBuffer
{
    mat4 bones[];
};

layout(location = 0) in vec3 inPosition;
layout(location = 4) in vec2 inTexCoord;
layout(location = 5) in mat4 inModel;
layout(location = 13) in uvec4 inInstanceIds;
layout(location = 14) in uvec4 inJoints;
layout(location = 15) in vec4 inWeights;

layout(location = 0) out float outLightDepth;
layout(location = 1) out vec2 outTexCoord;
layout(location = 2) flat out uint outMaterialId;
layout(location = 3) flat out uint outLevel;

out gl_PerVertex
{
    vec4  gl_Position;
    float gl_ClipDistance[4];
};

const uint kNoSkin = 0xFFFFFFFFu;

vec3 SkinPosition(uint boneOffset)
{
    if (boneOffset == kNoSkin)
        return inPosition;
    vec3 pos = vec3(0.0);
    for (int i = 0; i < 4; ++i)
    {
        float w = inWeights[i];
        if (w <= 0.0)
            continue;
        pos += (bones[boneOffset + inJoints[i]] * vec4(inPosition, 1.0)).xyz *
               w;
    }
    return pos;
}

void main()
{
    uvec4 record = drawRecords[gl_DrawIDARB];
    uint  level  = record.x;

    vec3 world = (inModel * vec4(SkinPosition(inInstanceIds.w), 1.0)).xyz;
    vec4 clip  = vsmLevels[level].viewProj * vec4(world, 1.0);

    // Level NDC -> raster NDC: the level covers `scale` of the viewport.
    // Affine in clip space, so it stays correct for perspective views.
    float levelSize = float(vsmLevels[level].info.x * int(kVsmPageSize));
    float scale     = levelSize / float(kVsmRasterSize);
    vec2  xy        = scale * (clip.xy + clip.w) - clip.w;
    gl_Position     = vec4(xy, 0.5 * clip.w, clip.w);

    // Dirty page rect, [x0, x1 + 1) pages, in raster NDC.
    vec4 pages = vec4(float(record.y & 0xFFu), float((record.y >> 8u) & 0xFFu),
                      float((record.y >> 16u) & 0xFFu) + 1.0,
                      float(record.y >> 24u) + 1.0);
    vec4 rect  = pages * float(kVsmPageSize) / float(kVsmRasterSize) * 2.0 -
                1.0;
    gl_ClipDistance[0] = xy.x - rect.x * clip.w;
    gl_ClipDistance[1] = rect.z * clip.w - xy.x;
    gl_ClipDistance[2] = xy.y - rect.y * clip.w;
    gl_ClipDistance[3] = rect.w * clip.w - xy.y;

    if (vsmLevels[level].info.z == kVsmLevelDirectional)
        outLightDepth = dot(world, vsm.lightDir.xyz);
    else
        outLightDepth = dot(world - vsmLevels[level].origin.xyz,
                            vsmLevels[level].axis.xyz);
    outTexCoord   = inTexCoord;
    outMaterialId = inInstanceIds.x;
    outLevel      = level;
}
