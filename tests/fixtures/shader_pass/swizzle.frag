#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_pass.inc"

layout(location = 0) out vec4 outColor;

// Rotates the channels of the scene where it has geometry.
void main()
{
    ivec2 px = ivec2(gl_FragCoord.xy);
    if (freyaIsSky(texelFetch(freyaSceneDepth, px, 0).r))
        discard;
    outColor = vec4(texelFetch(freyaSceneColor, px, 0).brg, 1.0);
}
