#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 1, binding = 0) uniform sampler2D uTextures[];
layout(input_attachment_index = 0, set = 2, binding = 0)
    uniform subpassInput uDepth;

layout(location = 0) in vec2  vUv;
layout(location = 1) in vec4  vColor;
layout(location = 2) flat in uint vTextureIndex;
layout(location = 3) in float vClipU;
layout(location = 4) in float vClipMax;
layout(location = 5) flat in uint vFlags;
layout(location = 6) in vec4  vOutlineColor;
layout(location = 7) in float vOutlineWidth;

layout(location = 0) out vec4 outColor;
// Reactive mask (translucent coverage). Only the HDR pass has it.
layout(location = 1) out float outReactive;

#include "Include/billboard_color.inc"

void main()
{
    vec4 color = BillboardColor();
    outColor    = color;
    outReactive = color.a;
}
