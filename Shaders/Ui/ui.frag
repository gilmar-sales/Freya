#version 450
#extension GL_GOOGLE_include_directive : require
#include "Material.inc"
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 1, binding = 0) uniform sampler2D uTextures[];

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 2) flat in uint vTextureIndex;
layout(location = 3) in float vClipU;
layout(location = 4) in float vClipMax;
layout(location = 5) flat in uint vFlags;
layout(location = 6) in vec4 vOutlineColor;
layout(location = 7) in float vOutlineWidth;
layout(location = 8) in vec2 vSizePx;
layout(location = 9) in float vRounding;
layout(location = 10) in float vBorderWidth;
layout(location = 11) in vec2 vUv01;
layout(location = 12) flat in vec4 vSegment;

layout(location = 13) flat in uint vMaskIndex;
layout(location = 14) flat in vec3 vMaterial;
layout(location = 0) out vec4 outColor;

const uint kMsdfGlyph = 512u;
const uint kSdfGlyph   = 1u;
const uint kSdfRounded = 2u;
const uint kClipU      = 4u;
const uint kClipRadial = 8u;

const uint kGradient = 32u;
const uint kLine = 64u;
const uint kShadow = 128u;
const uint kMaterial = 256u;

float sdRoundedBox(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// The mask is evaluated in local coordinates, independently of atlas UVs.
vec4 paintSprite()
{
    vec4 color = texture(uTextures[nonuniformEXT(vTextureIndex)], vUv) * vColor;
    vec2 p = abs(2.0 * vUv01 - 1.0);
    int mask = int(vMaterial.x);
    float dist;
    if (mask == 1)
        dist = length(p) - 1.0;
    else if (mask == 2)
        dist = p.x + p.y - 1.0;
    else if (mask == 3)
        dist = max(p.y, p.x + 0.5 * p.y) - 1.0;
    else
    {
        vec2 halfSize = 0.5 * vSizePx;
        dist = sdRoundedBox(p * halfSize, halfSize,
                            clamp(vRounding, 0.0, min(halfSize.x, halfSize.y)));
    }
    float aa = max(0.5 * fwidth(dist), 1e-5);
    color.a *= 1.0 - smoothstep(-aa, aa, dist);
    if (vMaskIndex != 0u)
        color.a *= texture(uTextures[nonuniformEXT(vMaskIndex)], vUv01).a;

    int effect = int(vMaterial.y);
    float phase = vMaterial.z;
    float amount = vOutlineWidth;
    vec3 light = vOutlineColor.rgb * vOutlineColor.a;
    if (effect == 1)
    {
        float x = dot(vUv01, vec2(0.75, 0.25)) - mix(-0.15, 1.15, phase);
        color.rgb += light * amount * (1.0 - smoothstep(0.0, 0.15, abs(x)));
    }
    else if (effect == 2)
    {
        vec2 cell = floor(vUv01 * 56.0);
        float noise = fract(52.982 * fract(dot(cell, vec2(0.06711, 0.00584))));
        float edge = phase * 1.2 - 0.1 - (0.6 * noise + 0.4 * vUv01.y);
        color.a *= mix(1.0, smoothstep(-0.04, 0.04, edge), amount);
        color.rgb += light * amount * (1.0 - smoothstep(0.0, 0.09, abs(edge)));
    }
    else if (effect == 3)
    {
        float stripe = 0.5 + 0.5 * cos(6.2831853 * (vUv01.y * 16.0 - phase));
        color.rgb = mix(color.rgb, color.rgb * (0.5 + stripe * 0.5)
                         + light * stripe * 0.24, amount);
    }
    if (effect == 4)
    {
        // Source must be a completed texture, never the active attachment.
        vec2 stepUV = vec2(length(dFdx(vUv)), length(dFdy(vUv))) * (phase * 4.0);
        vec3 sum = vec3(0.0);
        for (int y = -2; y <= 2; ++y)
            for (int x = -2; x <= 2; ++x)
            {
                float w = float((3 - abs(x)) * (3 - abs(y)));
                vec2 uv = clamp(vUv + stepUV * vec2(x, y), 0.001, 0.999);
                sum += w * texture(uTextures[nonuniformEXT(vTextureIndex)], uv).rgb;
            }
        color.rgb = mix(color.rgb, vColor.rgb * sum / 81.0, amount);
    }
    if (effect >= 16)
        color.rgb = mix(color.rgb, customUiColor(effect - 16, vUv01, color.rgb,
                                                 light, phase), amount);
    return color;
}

void main()
{
    if ((vFlags & kClipU) != 0u && vClipU > vClipMax)
        discard;

    if ((vFlags & kClipRadial) != 0u)
    {
        // Full-rect pie wipe (clockwise from top). No circular mask so the
        // sweep covers the entire slot square / rounded rect.
        vec2  p   = vUv01 - vec2(0.5);
        float ang = atan(p.x, -p.y); // [-PI, PI], 0 at top
        float t   = ang * (0.5 / 3.14159265);
        if (t < 0.0)
            t += 1.0;
        if (t > vClipMax)
            discard;
    }

    vec4 color;

    if ((vFlags & kMaterial) != 0u)
        color = paintSprite();
    else if ((vFlags & kLine) != 0u)
    {
        vec2 p = vUv01 * vSizePx;
        vec2 ab = vSegment.zw - vSegment.xy;
        vec2 ap = p - vSegment.xy;
        float t = clamp(dot(ap, ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
        float d = length(ap - t * ab) - vRounding;
        color = vec4(vColor.rgb, vColor.a * (1.0 - smoothstep(-0.6, 0.6, d)));
    }
    else if ((vFlags & (kGradient | kShadow)) != 0u)
    {
        vec2 p = (vUv01 - 0.5) * vSizePx;
        vec2 halfSize = vSizePx * 0.5 - vBorderWidth;
        float r = clamp(vRounding, 0.0, min(halfSize.x, halfSize.y));
        float d = sdRoundedBox(p, halfSize, r);
        if ((vFlags & kShadow) != 0u)
            color = vec4(vColor.rgb, vColor.a *
                         (1.0 - smoothstep(-vBorderWidth, vBorderWidth, d)));
        else
        {
            float t = vClipMax < 0.5 ? vUv01.x : vClipMax < 1.5 ? vUv01.y :
                      min(1.0, length(vUv01 * 2.0 - 1.0));
            color = mix(vColor, vOutlineColor, t);
            color.a *= 1.0 - smoothstep(-0.5, 0.5, d);
        }
    }
    else if ((vFlags & (kSdfGlyph | kMsdfGlyph)) != 0u)
    {
        vec4  texel = texture(uTextures[nonuniformEXT(vTextureIndex)], vUv);
        bool msdf = (vFlags & kMsdfGlyph) != 0u;
        float d = msdf ? max(min(texel.r, texel.g),
                             min(max(texel.r, texel.g), texel.b)) : texel.r;
        float fw    = max(fwidth(d) * (msdf ? 0.60 : 1.0), 1e-5);
        float fill  = smoothstep(0.5 - fw, 0.5 + fw, d);
        if (vOutlineWidth < 1e-4)
        {
            color = vec4(vColor.rgb, vColor.a * fill);
        }
        else
        {
            float edge = 0.5 - clamp(vOutlineWidth, 0.0, 0.49);
            float ring = smoothstep(edge - fw, edge + fw, d);
            color      = mix(vOutlineColor, vColor, fill);
            color.a *= ring;
        }
    }
    else if ((vFlags & kSdfRounded) != 0u)
    {
        vec2  halfSize = max(vSizePx * 0.5, vec2(1e-4));
        vec2  p        = (vUv01 - vec2(0.5)) * vSizePx;
        float r        = clamp(vRounding, 0.0, min(halfSize.x, halfSize.y));
        float dist     = sdRoundedBox(p, halfSize, r);
        float fw       = max(fwidth(dist), 1e-4);
        float outer    = 1.0 - smoothstep(-fw, fw, dist);

        if (vBorderWidth > 1e-4)
        {
            float bw = min(vBorderWidth, min(halfSize.x, halfSize.y));
            float innerDist =
                sdRoundedBox(p, halfSize - vec2(bw), max(r - bw, 0.0));
            float inner = 1.0 - smoothstep(-fw, fw, innerDist);
            float ring  = clamp(outer - inner, 0.0, 1.0);
            color       = vec4(mix(vOutlineColor.rgb, vColor.rgb, inner),
                               max(vColor.a * inner, vOutlineColor.a * ring));
        }
        else
        {
            // Optional texture under the SDF mask (skinned rounded panels).
            vec4 texel = texture(uTextures[nonuniformEXT(vTextureIndex)], vUv);
            color      = vec4(texel.rgb * vColor.rgb, texel.a * vColor.a * outer);
        }
    }
    else
    {
        vec4 texel = texture(uTextures[nonuniformEXT(vTextureIndex)], vUv);
        color      = texel * vColor;
    }

    if (color.a < 0.001)
        discard;
    outColor = color;
}
