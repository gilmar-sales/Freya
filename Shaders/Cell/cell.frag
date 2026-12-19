#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D inScene;
layout(set = 0, binding = 1) uniform sampler2D inDepth;
layout(set = 0, binding = 2) uniform sampler2D inNormal;

#include "Include/gbuffer.inc"

layout(set = 1, binding = 0) uniform sampler2D inAlbedo;
layout(std140, set = 1, binding = 1) uniform MaterialMask {
    uvec4 bits[8];
    uint count;
} mask;

layout(push_constant) uniform CellPush {
    float bands;
    float edgeDepthScale;
    float edgeNormalScale;
    float strength;
    vec4 edgeColor;
    float reverseZ;
    float shadowLift;
    float edgeWidth;
} push;

float SampleDepth(vec2 uv) {
    return texture(inDepth, uv).r;
}

vec3 SampleNormal(vec2 uv) {
    return GBufferUnpackNormal(texture(inNormal, uv));
}

bool IsSky(float depth) {
    if (push.reverseZ > 0.5)
        return depth <= 1e-6;
    return depth >= 0.999999;
}

bool MaterialIncluded(uint matId) {
    if (mask.count == 0u)
        return true;
    uint word = mask.bits[matId >> 7u][(matId >> 5u) & 3u];
    return (word & (1u << (matId & 31u))) != 0u;
}

float SampleLight(vec2 uv) {
    vec3 scene = texture(inScene, uv).rgb;
    // The sRGB G-buffer sampler already returns linear RGB.
    vec3 albedoLin = texture(inAlbedo, uv).rgb;
    float albedoLuma =
        max(dot(albedoLin, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
    float luma = max(dot(scene, vec3(0.2126, 0.7152, 0.0722)), 0.0);
    return luma / albedoLuma;
}

void main() {
    vec3 scene = texture(inScene, inUV).rgb;
    float depth = SampleDepth(inUV);
    uint matId = uint(texture(inAlbedo, inUV).a * 255.0 + 0.5);
    if (IsSky(depth) || !MaterialIncluded(matId)) {
        outColor = vec4(scene, 1.0);
        return;
    }

    ivec2 size = textureSize(inDepth, 0);
    vec2 texel = 1.0 / vec2(size);

    // Soften light before banding so close-up shadow texels do not snap
    // into a hard checkerboard of cel bands.
    float lightSum = 0.0;
    float weightSum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 uv = inUV + texel * vec2(float(x), float(y)) * 1.5;
            float w = (x == 0 && y == 0) ? 2.0 : 1.0;
            lightSum += SampleLight(uv) * w;
            weightSum += w;
        }
    }
    float lightSmooth = lightSum / max(weightSum, 1e-4);

    float widthPx =
        max(push.edgeWidth, 1.0) * max(float(size.y) / 1080.0, 1.0);
    vec2 step = texel * widthPx;

    float gx = SampleDepth(inUV + vec2(step.x, 0.0)) -
               SampleDepth(inUV - vec2(step.x, 0.0));
    float gy = SampleDepth(inUV + vec2(0.0, step.y)) -
               SampleDepth(inUV - vec2(0.0, step.y));
    float edgeDepth = length(vec2(gx, gy)) * push.edgeDepthScale;

    // Wider normal kernel + deadzone: kills axis-aligned hatch from
    // magnified normal-map / micro-curvature when the camera is close.
    vec2 nStep = step * 1.75;
    vec3 n0 = SampleNormal(inUV);
    vec3 nx = SampleNormal(inUV + vec2(nStep.x, 0.0));
    vec3 ny = SampleNormal(inUV + vec2(0.0, nStep.y));
    float nDiff =
        (1.0 - clamp(dot(n0, nx), 0.0, 1.0)) +
        (1.0 - clamp(dot(n0, ny), 0.0, 1.0));
    const float kNormalDeadzone = 0.08;
    float edgeNormal =
        max(nDiff - kNormalDeadzone, 0.0) * push.edgeNormalScale;

    float bands = max(push.bands, 1.0);
    // Space bands over two exposure stops and repeat across the HDR range.
    // Apply only the rounding correction to preserve local shadow contrast
    // even when the filter straddles a silhouette.
    float stops = log2(max(lightSmooth, 1e-4));
    float stepEV = 2.0 / bands;
    // A hard threshold turns smooth, view-dependent lighting on a plane
    // into a false shadow boundary. Widen the transition on flat surfaces
    // and keep distinct bands where the normal changes across the kernel.
    float band = stops / stepEV;
    float halfWidth = mix(0.5, 0.02, smoothstep(0.0, 0.001, nDiff));
    float blend = smoothstep(0.5 - halfWidth, 0.5 + halfWidth, fract(band));
    float snapped = (floor(band) + blend) * stepEV;
    float gain = exp2(snapped - stops);
    float lift = clamp(push.shadowLift, 0.0, 1.0);
    gain *= 1.0 + lift * (1.0 - smoothstep(0.0, 1.0, lightSmooth));
    vec3 cel = scene * gain;

    // Prefer depth silhouettes; only keep strong normal creases.
    float edge =
        clamp(max(edgeDepth, edgeNormal * 0.85) * push.strength, 0.0, 1.0);
    outColor = vec4(mix(cel, push.edgeColor.rgb, edge), 1.0);
}
