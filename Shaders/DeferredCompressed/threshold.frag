#version 450
#extension GL_GOOGLE_include_directive : require

layout(binding = 0) uniform sampler2D inSceneColor;
#include "bloom_params.inc"

layout(location = 0) in vec2 inTexCoord;
layout(location = 0) out vec4 outColor;

const vec3 luma = vec3(0.2126, 0.7152, 0.0722);

// Extract before averaging the boxes to retain narrow HDR highlights.
vec3 bloomTap(vec2 uv) {
    vec3 scene = max(texture(inSceneColor, uv).rgb, vec3(0.0));
    float threshold = pc.bloomThreshold;
    if (threshold <= 0.0)
        return scene;

    float luminance = dot(scene, luma);
    float knee = threshold * 0.5;
    float soft = clamp(luminance - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / max(4.0 * knee, 1e-5);
    float contribution = max(soft, luminance - threshold);
    return scene * (contribution / max(luminance, 1e-5));
}

// Normalized Karis average on the first reduction only. An isolated hot
// box gets less weight, while a uniformly bright area keeps its radiance.
vec4 bloomBox(vec3 color) {
    return vec4(color, 1.0) / (1.0 + dot(color, luma));
}

#include "bloom_filter.inc"

void main() {
    // Scale the filter with the destination pixel footprint.
    vec2 stepUV = 0.5 * pc.filterRadius * fwidth(inTexCoord);
    vec3 color = bloomFilter(inTexCoord, stepUV) * pc.bloomExtractScale;
    outColor = vec4(clamp(color, 0.0, 65504.0), 1.0);
}
