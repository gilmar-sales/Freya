// Billboard color for the HDR and LDR variants. The includer declares the
// texture array, the input attachment and the varyings.

const uint kFlagSdf  = 8u;
const uint kFlagSoft = 16u;

vec4 BillboardColor()
{
    if (vClipU > vClipMax)
        discard;

    vec4 texel = texture(uTextures[nonuniformEXT(vTextureIndex)], vUv);
    vec4 color;
    if ((vFlags & kFlagSdf) != 0u)
    {
        float d    = texel.r;
        float fw   = max(fwidth(d), 1e-5);
        float fill = smoothstep(0.5 - fw, 0.5 + fw, d);
        if (vOutlineWidth < 1e-4)
        {
            color = vec4(vColor.rgb, vColor.a * fill);
        }
        else
        {
            float edge = 0.5 - clamp(vOutlineWidth, 0.0, 0.49);
            float ring = smoothstep(edge - fw, edge + fw, d);
            color      = mix(vOutlineColor, vColor, fill);
            color.a   *= ring;
        }
    }
    else
    {
        color = texel * vColor;
    }

    if (color.a < 0.001)
        discard;

    // Soft particle fade: blend out where the billboard intersects geometry.
    // vOutlineWidth repurposed as NDC softFadeRange when kFlagSoft is set.
    if ((vFlags & kFlagSoft) != 0u)
    {
        float sceneDepth = subpassLoad(uDepth).r;
        float fragDepth  = gl_FragCoord.z;
        float range      = max(vOutlineWidth, 1e-5);
        float fade = clamp(abs(sceneDepth - fragDepth) / range, 0.0, 1.0);
        color.a *= fade;
        if (color.a < 0.001)
            discard;
    }

    return color;
}
