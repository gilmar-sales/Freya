#ifndef FREYA_PASS_INC
#define FREYA_PASS_INC

#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "freya_frame.inc"
#include "velocity.inc"

// Copies of the scene, valid with ShaderPassDesc::readsScene.
layout(set = 0, binding = 2) uniform sampler2D freyaSceneColor;
layout(set = 0, binding = 3) uniform sampler2D freyaSceneDepth;

// Bindless textures: sample with FREYA_TEXTURE(p.someTex).
layout(set = 1, binding = 0) uniform sampler2D freyaTextures[];
#define FREYA_TEXTURE(i) freyaTextures[nonuniformEXT(i)]

// World position of the pixel at uv (0..1, top left) with device depth.
vec3 freyaWorldFromDepth(vec2 uv, float depth)
{
    vec4 p = freya.invViewProj * vec4(uv * 2.0 - 1.0, depth, 1.0);
    return p.xyz / p.w;
}

// True when device depth holds no geometry (sky).
bool freyaIsSky(float depth)
{
    return freya.reverseZ != 0u ? depth <= 1e-6 : depth >= 0.999999;
}

// Motion vectors: pass both clip values to the fragment shader and write
// freyaVelocity(curr, prev) to location 1.
vec3 freyaCurrClip(vec3 world)
{
    vec4 c = freya.motionViewProj * vec4(world, 1.0);
    return vec3(c.xy * freya.renderSize, c.w);
}

vec3 freyaPrevClip(vec3 previousWorld)
{
    vec4 c = freya.prevViewProj * vec4(previousWorld, 1.0);
    return vec3(c.xy * freya.renderSize, c.w);
}

vec2 freyaVelocity(vec3 currClip, vec3 prevClip)
{
    return VelocityFromClip(currClip, prevClip);
}

// World XZ of the current CameraGrid vertex (6 vertices per cell). The grid
// keeps gridSpacing near the camera and stretches out to gridExtent.
vec2 freyaGridAxis(vec2 index)
{
    float half_ = 0.5 * float(freya.gridCells);
    vec2  t     = index / half_ - 1.0;
    float rest  = max(freya.gridExtent - freya.gridSpacing * half_, 0.0);
    return freya.gridSpacing * half_ * t + rest * t * t * t * t * sign(t);
}

vec2 freyaGridXZ(int vertexIndex)
{
    const ivec2 corners[6] = ivec2[](ivec2(0, 0), ivec2(0, 1), ivec2(1, 0),
                                     ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));
    int   cell   = vertexIndex / 6;
    int   cells  = int(freya.gridCells);
    ivec2 index  = ivec2(cell % cells, cell / cells) + corners[vertexIndex % 6];
    vec2  center = floor(freya.cameraPos.xz / freya.gridSpacing) *
                  freya.gridSpacing;
    return center + freyaGridAxis(vec2(index));
}

#endif
