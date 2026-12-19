#version 450
#extension GL_GOOGLE_include_directive : require

#include "bloom_params.inc"

layout(binding = 0) uniform sampler2D inLevel;
layout(location = 0) in vec2 inTexCoord;
layout(location = 0) out vec4 outColor;

vec3 bloomTap(vec2 uv) {
    return texture(inLevel, uv).rgb;
}

vec4 bloomBox(vec3 color) {
    return vec4(color, 1.0);
}

#include "bloom_filter.inc"

void main() {
    vec2 texel = 1.0 / vec2(textureSize(inLevel, 0));
    outColor = vec4(bloomFilter(inTexCoord, texel * pc.filterRadius), 1.0);
}
