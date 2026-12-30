#version 450
#extension GL_GOOGLE_include_directive : require

#include "Include/fog_math.inc"

layout(binding = 0) uniform sampler2D inScene;
layout(binding = 1) uniform sampler2D inBloom;

// Auto exposure multiplier of this frame (1.0 when auto exposure is off).
layout(std430, binding = 2) readonly buffer ExposureBuffer {
    float factor;
} exposure;

// Scene depth, used to tell sky pixels apart.
layout(binding = 3) uniform sampler2D inDepth;

// Volumetric clouds (CloudPass), half resolution: rgb = linear in-scatter,
// a = transmittance over the sky. 1x1 (0,0,0,1) when clouds are off.
layout(binding = 5) uniform sampler2D inClouds;
// Share of the background each translucent pixel lets through, encoded by
// BackgroundShare in oit_accum.frag. White without translucent surfaces.
layout(binding = 6) uniform sampler2D inBackground;

// Per-frame sky parameters. Std140 mirror of Freya's SkyUniforms (CompositePass.hpp):
// keep both in sync. All zero = procedural sky and sky fade off.
layout(std140, binding = 4) uniform SkyBlock {
    mat4 invViewProjection; // inverse of projection * view
    vec4 zenith;            // rgb, w = intensity
    vec4 horizon;           // rgb
    vec4 ground;            // rgb
    vec4 sunDirection;      // xyz unit (+Y up, zero = no sun), w = sun intensity
    vec4 params;            // x = procedural sky on, y = reverse-Z depth,
                            // z/w = sky fade start/end (off while w <= z)
    vec4 cameraPosition;    // xyz world, w scene exposure
    vec4 fogParams;         // x density (0 = no sky fog), y falloff, z base,
                            // w distance start
    vec4 fogColor;          // rgb in-scatter, w sun in-scatter
    vec4 fogSun;            // xyz toward the sun
    vec4 sunColor;          // rgb scale of the fog\'s sun term
} skyUbo;

layout(push_constant) uniform PushConstants {
    // vec4 first: it needs 16-byte alignment, the floats pack after it.
    vec4  background;    // straight RGBA, used when useCoverage > 0.5
                         // (window sky fill reads rgb only)
    float tonemapHdr;    // 0 = LDR passthrough, 1 = ACES, 2 = AgX,
                         // 3 = Khronos PBR Neutral, then sRGB
    float bloomStrength;
    float fxaaEnabled;
    float sceneBlur;     // UI backdrop blur radius in pixels, 0 = off
    float useCoverage;   // 1 = coverage alpha over `background`, 2 = same, reverse-Z
                         // 3 = opaque, `background` in the sky, 4 = same, reverse-Z
} pc;

layout(location = 0) in vec2 inTexCoord;
layout(location = 0) out vec4 outColor;

// The exact sRGB transfer function, what displays decode.
vec3 encodeSrgb(vec3 c) {
    return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92,
               lessThanEqual(c, vec3(0.0031308)));
}

vec3 ACESFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// Sigmoid of AgX, a polynomial fit over its normalized log2 range.
vec3 agxContrast(vec3 x) {
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x +
           0.4298 * x2 + 0.1191 * x - 0.00232;
}

// AgX (Sobotka), as in three.js: inset in Rec.2020, log2, sigmoid, outset.
// Linear sRGB in and out. Columns of each matrix on their own lines.
vec3 agxTonemap(vec3 color) {
    const mat3 toRec2020 = mat3(0.6274, 0.0691, 0.0164,
                                0.3293, 0.9195, 0.0880,
                                0.0433, 0.0113, 0.8956);
    const mat3 fromRec2020 = mat3(1.6605, -0.1246, -0.0182,
                                  -0.5876, 1.1329, -0.1006,
                                  -0.0728, -0.0083, 1.1187);
    const mat3 inset = mat3(
        0.856627153315983, 0.137318972929847, 0.11189821299995,
        0.0951212405381588, 0.761241990602591, 0.0767994186031903,
        0.0482516061458583, 0.101439036467562, 0.811302368396859);
    const mat3 outset = mat3(
        1.1271005818144368, -0.1413297634984383, -0.14132976349843826,
        -0.11060664309660323, 1.157823702216272, -0.11060664309660294,
        -0.016493938717834573, -0.016493938717834257, 1.2519364065950405);
    const float kMinEv = -12.47393;
    const float kMaxEv = 4.026069;

    color = inset * (toRec2020 * color);
    color = log2(max(color, vec3(1e-10)));
    color = clamp((color - kMinEv) / (kMaxEv - kMinEv), 0.0, 1.0);
    color = outset * agxContrast(color);
    color = pow(max(color, vec3(0.0)), vec3(2.2));
    return clamp(fromRec2020 * color, 0.0, 1.0);
}

// Khronos PBR Neutral: base colors pass unchanged, only highlights are
// compressed and desaturated.
vec3 neutralTonemap(vec3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;

    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;

    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression)
        return color;

    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;

    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return mix(color, vec3(newPeak), g);
}

// Display-referred color of linear scene radiance.
vec3 displayColor(vec3 radiance) {
    vec3 exposed = radiance * exposure.factor;
    if (pc.tonemapHdr > 2.5)
        return encodeSrgb(clamp(neutralTonemap(exposed), 0.0, 1.0));
    if (pc.tonemapHdr > 1.5)
        return encodeSrgb(agxTonemap(exposed));
    return encodeSrgb(ACESFilm(exposed));
}

// Linear HDR radiance of the procedural sky along the view ray through uv.
// Two depths on the same ray give its direction without the camera position.
vec3 viewDirection(vec2 uv) {
    vec2 ndc = uv * 2.0 - 1.0;
    vec4 a   = skyUbo.invViewProjection * vec4(ndc, 0.25, 1.0);
    vec4 b   = skyUbo.invViewProjection * vec4(ndc, 0.75, 1.0);
    // Depth 0.75 is farther than 0.25 with standard Z, and nearer with reverse Z.
    // Pick the order that points away from the camera in both.
    vec3 dir = skyUbo.params.y > 0.5
        ? normalize(a.xyz / a.w - b.xyz / b.w)
        : normalize(b.xyz / b.w - a.xyz / a.w);
    return dir;
}

// Height fog over the sky ray, the same medium the geometry is in, so the
// horizon and the distant clouds take the fog color. Rays end at
// kSkyFogDistance, so uniform fog does not depend on an infinite path.
const float kSkyFogDistance = 2000.0;

float skyFogTransmittance(vec3 dir, float distance) {
    float od = FogOpticalDepth(skyUbo.fogParams.x, skyUbo.fogParams.y,
                               skyUbo.fogParams.z, skyUbo.cameraPosition.y,
                               dir.y, max(distance - skyUbo.fogParams.w, 0.0));
    return exp(-min(od, kFogMaxExponent));
}

vec3 skyFogColor(vec3 dir) {
    vec3 color  = skyUbo.fogColor.rgb;
    vec3 sunDir = skyUbo.fogSun.xyz;
    if (skyUbo.fogColor.w > 0.0 && dot(sunDir, sunDir) > 1e-8)
        color += skyUbo.sunColor.rgb * skyUbo.fogColor.w * 4.0 * 3.14159265 *
                 FogHenyeyGreenstein(dot(dir, normalize(sunDir)),
                                     kFogAnisotropy);
    return color;
}

vec3 skyRadiance(vec3 dir) {
    vec3 col = dir.y >= 0.0
        ? mix(skyUbo.horizon.rgb, skyUbo.zenith.rgb, pow(dir.y, 0.6))
        : mix(skyUbo.horizon.rgb, skyUbo.ground.rgb, clamp(-dir.y * 4.0, 0.0, 1.0));
    col *= skyUbo.zenith.w;

    vec3 sunDir = skyUbo.sunDirection.xyz;
    if (dot(sunDir, sunDir) > 1e-8 && skyUbo.sunDirection.w > 0.0) {
        float cosSun = max(dot(dir, normalize(sunDir)), 0.0);
        col += skyUbo.sunDirection.w * pow(cosSun, 256.0) * vec3(1.0, 0.95, 0.85);
    }
    return col;
}

// Display-referred color of the sky behind uv, clouds and fog included.
// Clouds are HDR in-scatter (rgb) over the sky with transmittance a. With
// clouds and fog off the sky is unchanged.
vec3 skyFill(vec2 uv) {
    vec4 cloud      = textureLod(inClouds, uv, 0.0);
    bool procedural = skyUbo.params.x > 0.5;
    bool fogged     = skyUbo.fogParams.x > 0.0;
    // Sky, clouds and fog are scene radiance, exposed like the geometry. The
    // clear color is not: it is display referred.
    float exposure = skyUbo.cameraPosition.w;
    if (!procedural) {
        // Clear sky: the background is already display referred, so the
        // cloud in-scatter and the fog are tonemapped on their own.
        vec3 cloudRgb = cloud.rgb * exposure;
        if (pc.tonemapHdr > 0.5)
            cloudRgb = displayColor(cloudRgb);
        vec3 clear = pc.background.rgb * cloud.a + cloudRgb;
        if (fogged) {
            vec3 dir     = viewDirection(uv);
            vec3 fogged3 = skyFogColor(dir) * exposure;
            if (pc.tonemapHdr > 0.5)
                fogged3 = displayColor(fogged3);
            vec3 flatDir = vec3(dir.x, max(dir.y, 0.0), dir.z);
            clear        = mix(fogged3, clear,
                               skyFogTransmittance(flatDir, kSkyFogDistance));
        }
        return clear;
    }
    vec3 dir = viewDirection(uv);
    vec3 sky = skyRadiance(dir);
    vec3 fill = sky * cloud.a + cloud.rgb;
    // Below the horizon there is no sky to see through fog: the ray is as
    // fogged as a level one.
    if (fogged) {
        vec3  flatDir = vec3(dir.x, max(dir.y, 0.0), dir.z);
        float t       = skyFogTransmittance(flatDir, kSkyFogDistance);
        fill          = mix(skyFogColor(dir), fill, t);
    }
    fill *= exposure;
    if (pc.tonemapHdr > 0.5)
        fill = displayColor(fill);
    return fill;
}

// Tint of the background behind the translucent surfaces at uv, as a factor
// on display-referred color.
vec3 backgroundShare(vec2 uv) {
    ivec2 size  = textureSize(inBackground, 0);
    ivec2 texel = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
    vec3  code  = texelFetch(inBackground, texel, 0).rgb;
    vec3  share = mix((code - 0.6) / 0.4, code / 0.4,
                      lessThan(code, vec3(0.5)));
    // Never pow(0): undefined for some drivers.
    return pow(clamp(share, 1e-6, 1.0), vec3(1.0 / 2.2));
}

// 0 = untouched, 1 = the geometry at uv is fully replaced by the sky.
float skyFade(vec2 uv, float depth) {
    if (skyUbo.params.w <= skyUbo.params.z)
        return 0.0;
    vec4 p = skyUbo.invViewProjection * vec4(uv * 2.0 - 1.0, depth, 1.0);
    float dist = distance(p.xyz / p.w, skyUbo.cameraPosition.xyz);
    return smoothstep(skyUbo.params.z, skyUbo.params.w, dist);
}

// Evaluate FXAA on the same display-referred color written by the composite.
vec3 compositeColor(vec2 uv) {
    vec3 color = textureLod(inScene, uv, 0.0).rgb;
    color += textureLod(inBloom, uv, 0.0).rgb * pc.bloomStrength;
    if (pc.tonemapHdr > 0.5) {
        // Relative auto exposure: bloom shares it, so it stays in scale.
        color = displayColor(color);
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
        if (sky) {
            color += skyFill(uv) * backgroundShare(uv) *
                     (1.0 - clamp(color, 0.0, 1.0));
        } else {
            // Blended after tonemapping, so far geometry matches the sky
            // exactly whatever the exposure is.
            float fade = skyFade(uv, depth);
            if (fade > 0.0)
                color = mix(color, skyFill(uv), fade);
        }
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
    glow       = displayColor(glow);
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

void shade() {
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

void main() {
    shade();
    if (pc.tonemapHdr > 0.5) {
        // Up to half a code of noise before the 8-bit store, so smooth
        // gradients do not band (interleaved gradient noise, Jimenez 2014).
        // Values on a code are unchanged.
        float noise = fract(52.9829189 *
                            fract(dot(gl_FragCoord.xy,
                                      vec2(0.06711056, 0.00583715))));
        outColor.rgb += (noise - 0.5) * (0.998 / 255.0);
    }
}
