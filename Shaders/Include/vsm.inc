#ifndef VSM_INC
#define VSM_INC

// Virtual shadow maps. Every shadow view is a set of "levels", each a grid
// of 128^2-texel pages covering one virtual depth map:
//   - the sun: kVsmLevelCount camera-centered clipmap levels, 64x64 pages
//     each (an 8192^2 map), addressed toroidally so they scroll cheaply;
//   - spot lights: one perspective view, point lights: six (cube faces),
//     each a mip chain of 32x32 .. 1x1 page grids.
// Only the pages visible pixels need are backed by a physical page of the
// shared pool; they stay cached across frames and are re-rendered only when
// invalidated.
//
// Mirrors src/Freya/Core/Passes/VirtualShadowMapLayout.hpp. Include this,
// declare the bindings, then include vsm_lookup.inc:
//   uniform VsmBuffer { VSM_UNIFORM_BODY } vsm;
//   buffer VsmLevels { VsmLevel vsmLevels[]; };
//   buffer VsmPageTable { uint vsmPages[]; };
//   buffer VsmLightViews { uint vsmLightViews[]; };   (local sampling)
//   uimage2D vsmPool (r32ui) + usampler2D vsmPoolTex  (VSM_SAMPLING)

const uint kVsmPageSize   = 128u;
const uint kVsmPageShift  = 7u;
const uint kVsmRasterSize = 8192u;

const uint kVsmPagesPerAxis = 64u;
const uint kVsmLevelCount   = 12u;

const uint kVsmLocalPagesPerAxis = 32u;
const uint kVsmLocalMips         = 6u;
const uint kVsmMaxLocalViews     = 64u;
const uint kVsmMaxLevels = kVsmLevelCount + kVsmMaxLocalViews * kVsmLocalMips;

// Page-table layout: the sun's levels, then each local view's mip chain.
const uint kVsmDirectionalEntries =
    kVsmLevelCount * kVsmPagesPerAxis * kVsmPagesPerAxis;
const uint kVsmLocalViewEntries = 1365u; // 32^2 + 16^2 + ... + 1^2
const uint kVsmTotalEntries =
    kVsmDirectionalEntries + kVsmMaxLocalViews * kVsmLocalViewEntries;

const uint kVsmNoView = 0xFFFFFFFFu;

const int kVsmLevelDirectional = 0;
const int kVsmLevelLocal       = 1;
const int kVsmLevelReset       = 1;
const int kVsmLevelInactive    = 2;

// Page table entry: physical page index | flags.
const uint kVsmPhysMask = 0xFFFFu;
const uint kVsmValid    = 1u << 16u;
const uint kVsmDirty    = 1u << 17u; // render this frame

// Encoded depth of an empty texel (no caster).
const uint kVsmEmpty = 0xFFFFFFFFu;

struct VsmLevel
{
    mat4  viewProj;   // world -> clip of the whole virtual area
    vec4  origin;     // dir: xy window origin, z texel, w page size
                      // local: xyz light position, w range
    ivec4 originPage; // dir: xy absolute page of the window origin
    ivec4 info;       // x pages per axis, y first entry, z type, w flags
    vec4  axis;       // local: xyz forward, w tan(half fov)
};

#define VSM_UNIFORM_BODY                                                    \
    mat4  lightView;   /* world -> sun light space (rotation only) */      \
    mat4  invViewProj; /* camera clip -> world */                          \
    vec4  lightDir;    /* xyz direction the sun travels, w enabled */      \
    vec4  cameraPos;   /* xyz camera, w pixel world size per meter */      \
    uvec4 info;        /* x frame, y pool pages per row, z sun light id,   \
                          w reverse-Z */                                    \
    uvec4 extent;      /* xy render extent, z instance count, w maxDraws */\
    vec4  bias;        /* x normal bias (texels), y depth bias (texels),   \
                          z slope bias, w min visibility */                 \
    uvec4 control;     /* x reset cache, y pool page count, z light tiles  \
                          per row, w filter */                             \
    vec4  lod;         /* x local texel scale relative to sun */          \
    uvec4 limits;      /* entries, occupied slots (low/high), view limit */

const uint kVsmHard = 0u;
const uint kVsmPcf2 = 1u;
const uint kVsmPcf4 = 2u;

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
