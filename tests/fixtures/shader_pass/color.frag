#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_pass.inc"

FREYA_PARAMS {
    vec3 color;
    uint tex;
} p;

layout(location = 0) out vec4 outColor;

void main()
{
    outColor = vec4(p.color * texture(FREYA_TEXTURE(p.tex), vec2(0.5)).rgb, 1.0);
}
