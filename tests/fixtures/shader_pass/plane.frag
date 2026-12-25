#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_pass.inc"

FREYA_PARAMS {
    vec3 color;
    uint tex;
    float height;
} p;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outVelocity;

void main()
{
    outColor    = vec4(p.color, 1.0);
    outVelocity = vec2(0.0);
}
