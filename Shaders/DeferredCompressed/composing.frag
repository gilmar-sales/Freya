#version 450

layout(binding = 0) uniform sampler2D inScene;
layout(binding = 1) uniform sampler2D inBloom;

// Auto exposure multiplier of this frame (1.0 when auto exposure is off).
layout(std430, binding = 2) readonly buffer ExposureBuffer {
    float factor;
} exposure;

// Scene depth, used to tell sky pixels apart.
layout(binding = 3) uniform sampler2D inDepth;

layout(push_constant) uniform PushConstants {
    // vec4 first: it needs 16-byte alignment, the floats pack after it.
    vec4  background;    // straight RGBA, used when useCoverage > 0.5
                         // (window sky fill reads rgb only)
    float tonemapHdr;    // 1 = ACES+gamma, 0 = LDR passthrough
    float bloomStrength;
    float fxaaEnabled;
    float sceneBlur;     // UI backdrop blur radius in pixels, 0 = off
    float useCoverage;   // 1 = coverage alpha over `background`, 2 = same, reverse-Z
                         // 3 = opaque, `background` in the sky, 4 = same, reverse-Z
} pc;

layout(location = 0) in vec2 inTexCoord;
layout(location = 0) out vec4 outColor;

vec3 ACESFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// Evaluate FXAA on the same display-referred color written by the composite.
vec3 compositeColor(vec2 uv) {
    vec3 color = textureLod(inScene, uv, 0.0).rgb;
    color += textureLod(inBloom, uv, 0.0).rgb * pc.bloomStrength;
    if (pc.tonemapHdr > 0.5) {
        // Relative auto exposure: bloom shares it, so it stays in scale.
        color = pow(ACESFilm(color * exposure.factor), vec3(1.0 / 2.2));
    }
    // Window path: put the clear color in the sky. Done per sample, so FXAA
    // and the UI blur see the same image that reaches the screen. Screen
    // blend: translucents, particles, fog and bloom write no depth, and a
    // plain replace would erase them where they cover the sky.
    if (pc.useCoverage > 2.5) {
        // Sampled by UV: depth is render-sized, the output may be upscaled.
        float depth = textureLod(inDepth, uv, 0.0).r;
        bool  sky =
            pc.useCoverage > 3.5 ? depth <= 1e-6 : depth >= 0.999999;
        if (sky)
            color += pc.background.rgb * (1.0 - clamp(color, 0.0, 1.0));
    }
    return color;
}

float luma(vec3 color) {
    return dot(color, vec3(0.299, 0.587, 0.114));
}

// Golden-angle disk blur used behind full-screen UI panels.
vec3 blurredColor(vec2 uv, float radiusPx) {
    vec2 pixel = 1.0 / vec2(textureSize(inScene, 0));
    vec3 sum = compositeColor(uv);
    float weight = 1.0;
    for (int i = 1; i < 24; ++i) {
        float r = sqrt(float(i) / 24.0) * radiusPx;
        float a = float(i) * 2.399963;
        float w = 1.0 - 0.5 * float(i) / 24.0;
        sum += compositeColor(uv + vec2(cos(a), sin(a)) * r * pixel) * w;
        weight += w;
    }
    return sum / weight;
}

// Opaque window paths: alpha 1. Preview path: scene coverage "over" the
// background color (alpha 0 background = transparent panel).
vec4 finish(vec3 color, vec2 uv) {
    if (pc.useCoverage < 0.5 || pc.useCoverage > 2.5)
        return vec4(color, 1.0);
    // The scene color format has no alpha: coverage is "not sky" in depth.
    float depth = texelFetch(inDepth, ivec2(gl_FragCoord.xy), 0).r;
    bool  sky   = pc.useCoverage > 1.5 ? depth <= 1e-6 : depth >= 0.999999;
    float geo   = sky ? 0.0 : 1.0;
    // Bloom is additive light with no geometry behind it: give the halo
    // its own coverage so it survives over a transparent background.
    vec3  glow = textureLod(inBloom, uv, 0.0).rgb * pc.bloomStrength;
    glow       = pow(ACESFilm(glow * exposure.factor), vec3(1.0 / 2.2));
    float halo = clamp(max(glow.r, max(glow.g, glow.b)), 0.0, 1.0);
    float cov  = max(geo, pc.tonemapHdr > 0.5 ? halo : 0.0);
    // Outside the geometry the color is pure glow: un-premultiply it.
    vec3 rgb = halo > geo ? min(color / max(halo, 1e-4), vec3(1.0)) : color;

    float bgA  = pc.background.a * (1.0 - cov);
    float outA = cov + bgA;
    vec3  outRgb = outA > 1e-5 ? (rgb * cov + pc.background.rgb * bgA) / outA
                               : pc.background.rgb;
    return vec4(outRgb, outA);
}

void main() {
    if (pc.sceneBlur > 0.5) {
        outColor = finish(blurredColor(inTexCoord, pc.sceneBlur), inTexCoord);
        return;
    }
    vec3 center = compositeColor(inTexCoord);
    if (pc.fxaaEnabled < 0.5) {
        outColor = finish(center, inTexCoord);
        return;
    }

    vec2 pixel = 1.0 / vec2(textureSize(inScene, 0));
    float m = luma(center);
    float nw = luma(compositeColor(inTexCoord + vec2(-1.0, -1.0) * pixel));
    float ne = luma(compositeColor(inTexCoord + vec2( 1.0, -1.0) * pixel));
    float sw = luma(compositeColor(inTexCoord + vec2(-1.0,  1.0) * pixel));
    float se = luma(compositeColor(inTexCoord + vec2( 1.0,  1.0) * pixel));
    float minLuma = min(m, min(min(nw, ne), min(sw, se)));
    float maxLuma = max(m, max(max(nw, ne), max(sw, se)));
    if (maxLuma - minLuma < max(0.0312, maxLuma * 0.125)) {
        outColor = finish(center, inTexCoord);
        return;
    }

    vec2 direction = vec2(-((nw + ne) - (sw + se)),
                           (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * (0.25 / 8.0), 1.0 / 128.0);
    direction = clamp(direction / (min(abs(direction.x), abs(direction.y)) + reduce),
                      vec2(-8.0), vec2(8.0)) * pixel;
    vec3 a = 0.5 * (compositeColor(inTexCoord + direction * (1.0 / 3.0 - 0.5)) +
                    compositeColor(inTexCoord + direction * (2.0 / 3.0 - 0.5)));
    vec3 b = a * 0.5 + 0.25 * (compositeColor(inTexCoord - direction * 0.5) +
                                compositeColor(inTexCoord + direction * 0.5));
    float bLuma = luma(b);
    outColor = finish(bLuma < minLuma || bLuma > maxLuma ? a : b, inTexCoord);
}
