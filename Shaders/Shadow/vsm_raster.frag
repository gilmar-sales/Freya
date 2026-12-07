#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// Writes the caster depth into the physical page backing this virtual
// texel, if that page is being re-rendered this frame. No attachments:
// imageAtomicMin keeps the nearest caster.

#include "Include/vsm.inc"
#include "Include/shadow_alpha.inc"

layout(std140, set = 2, binding = 0) uniform VsmBuffer
{
    VSM_UNIFORM_BODY
}
vsm;

layout(std430, set = 2, binding = 1) readonly buffer VsmPageTable
{
    uint vsmPages[];
};

layout(set = 2, binding = 8, r32ui) uniform uimage2D vsmPool;

layout(std430, set = 2, binding = 17) readonly buffer VsmLevels
{
    VsmLevel vsmLevels[];
};

layout(std430, set = 2, binding = 18) readonly buffer VsmLightViews
{
    uint vsmLightViews[];
};

#include "Include/vsm_lookup.inc"

layout(location = 0) in float inLightDepth;
layout(location = 1) in vec2 inTexCoord;
layout(location = 2) flat in uint inMaterialId;
layout(location = 3) flat in uint inLevel;

void main()
{
    ivec2 texel     = ivec2(gl_FragCoord.xy);
    ivec2 localPage = texel >> int(kVsmPageShift);
    if (!VsmPageInLevel(inLevel, localPage))
        return;
    uint entry = vsmPages[VsmEntryIndex(inLevel, localPage)];
    if ((entry & (kVsmValid | kVsmDirty)) != (kVsmValid | kVsmDirty))
        return;

    discardMaskedShadow(inTexCoord, inMaterialId);
    imageAtomicMin(vsmPool, VsmPhysicalTexel(entry, texel),
                   VsmEncodeDepth(inLightDepth));
}
