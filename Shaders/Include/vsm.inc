#ifndef VSM_INC
#define VSM_INC

// Virtual shadow map for the directional light: kVsmLevelCount clipmap
// levels centered on the camera, each a 8192^2 virtual depth map split
// into 64x64 pages of 128^2 texels. Only the pages that visible pixels
// need are backed by a physical page in the pool; they stay cached across
// frames and are re-rendered only when invalidated.
//
// Mirrors src/Freya/Core/Passes/VirtualShadowMap.hpp. Include this, then
// declare the bindings, then include vsm_lookup.inc:
//   uniform VsmBuffer { VSM_UNIFORM_BODY } vsm;
//   buffer VsmPageTable { uint vsmPages[]; };
//   uimage2D vsmPool (r32ui)    (VSM_SAMPLING only)

const uint kVsmPageSize      = 128u;
const uint kVsmPageShift     = 7u;
const uint kVsmPagesPerAxis  = 64u;
const uint kVsmPagesPerLevel = kVsmPagesPerAxis * kVsmPagesPerAxis;
const uint kVsmVirtualSize   = kVsmPageSize * kVsmPagesPerAxis;
const uint kVsmLevelCount    = 12u;

// Page table entry: physical page index | flags.
const uint kVsmPhysMask = 0xFFFFu;
const uint kVsmValid    = 1u << 16u;
const uint kVsmDirty    = 1u << 17u; // render this frame

// Encoded depth of an empty texel (no caster).
const uint kVsmEmpty = 0xFFFFFFFFu;

struct VsmLevel
{
    vec4  origin;     // xy light-space window origin, z texel size,
                      // w page world size
    ivec4 originPage; // xy absolute page of the window origin
};

#define VSM_UNIFORM_BODY                                                    \
    mat4  lightView;   /* world -> light space (rotation only) */          \
    mat4  invViewProj; /* camera clip -> world */                          \
    vec4  lightDir;    /* xyz direction light travels, w enabled */        \
    vec4  cameraPos;   /* xyz camera, w pixel world size per meter */      \
    uvec4 info;        /* x frame, y pool pages per row, z light id,       \
                          w reverse-Z */                                    \
    uvec4 extent;      /* xy render extent, z instance count, w maxDraws */\
    vec4  bias;        /* x normal bias (texels), y depth bias (texels),   \
                          z slope bias, w min visibility */                 \
    uvec4 control;     /* x reset cache, y pool page count */              \
    VsmLevel levels[kVsmLevelCount];

// Order-preserving float -> uint so atomicMin keeps the nearest caster.
uint VsmEncodeDepth(float d)
{
    uint u = floatBitsToUint(d);
    return (u & 0x80000000u) != 0u ? ~u : (u | 0x80000000u);
}

float VsmDecodeDepth(uint u)
{
    return uintBitsToFloat((u & 0x80000000u) != 0u ? (u & 0x7FFFFFFFu)
                                                   : ~u);
}

#endif
