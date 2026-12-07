#ifndef VSM_LOOKUP_INC
#define VSM_LOOKUP_INC

// Virtual shadow map addressing and sampling. Requires vsm.inc and the
// `vsm` / `vsmPages` (and, with VSM_SAMPLING, `vsmPool` plus the
// `vsmPoolTex` usampler2D view of it) bindings.

// Coarsest level whose window still covers the point and whose texels are
// no bigger than the pixel footprint. Shared by page marking and sampling,
// so they always agree on the level.
uint VsmSelectLevel(vec3 worldPos)
{
    float dist = max(length(worldPos - vsm.cameraPos.xyz), 1e-4);
    // Window half-size minus one page of snapping slack.
    float coverHalf =
        vsm.levels[0].origin.w * (float(kVsmPagesPerAxis) * 0.5 - 1.0);
    int coverLevel = int(ceil(log2(max(dist / coverHalf, 1e-6))));
    float pixelWorld = dist * vsm.cameraPos.w;
    int resLevel =
        int(floor(log2(max(pixelWorld / vsm.levels[0].origin.z, 1e-6))));
    return uint(clamp(max(coverLevel, resLevel), 0, int(kVsmLevelCount) - 1));
}

vec2 VsmLightXY(vec3 worldPos)
{
    return (vsm.lightView * vec4(worldPos, 1.0)).xy;
}

// Virtual texel coordinates (continuous) of a light-space point.
vec2 VsmVirtualTexel(uint level, vec2 lightXY)
{
    return (lightXY - vsm.levels[level].origin.xy) /
           vsm.levels[level].origin.z;
}

uint VsmEntryIndex(uint level, ivec2 localPage)
{
    ivec2 absPage = vsm.levels[level].originPage.xy + localPage;
    ivec2 slot    = absPage & ivec2(int(kVsmPagesPerAxis) - 1);
    return level * kVsmPagesPerLevel + uint(slot.y) * kVsmPagesPerAxis +
           uint(slot.x);
}

bool VsmLocalPageInWindow(ivec2 localPage)
{
    return all(greaterThanEqual(localPage, ivec2(0))) &&
           all(lessThan(localPage, ivec2(int(kVsmPagesPerAxis))));
}

ivec2 VsmPhysicalTexel(uint entry, ivec2 virtualTexel)
{
    uint  phys = entry & kVsmPhysMask;
    uint  row  = vsm.info.y;
    ivec2 page = ivec2(int(phys % row), int(phys / row));
    return page * int(kVsmPageSize) +
           (virtualTexel & ivec2(int(kVsmPageSize) - 1));
}

#ifdef VSM_SAMPLING
// Occluder depth at one virtual texel, or false when its page is not
// resident (the caller falls back to a coarser level).
bool VsmFetch(uint level, ivec2 texel, out uint encoded)
{
    encoded           = kVsmEmpty;
    ivec2 localPage   = texel >> int(kVsmPageShift);
    if (!VsmLocalPageInWindow(localPage))
        return false;
    uint entry = vsmPages[VsmEntryIndex(level, localPage)];
    if ((entry & kVsmValid) == 0u)
        return false;
    encoded = imageLoad(vsmPool, VsmPhysicalTexel(entry, texel)).r;
    return true;
}

// Directional visibility in [0, 1] with a 3x3 tent (bilinear PCF) filter.
// Returns 1 when no level has the needed pages.
float SampleVsmShadow(vec3 worldPos, vec3 N, vec3 L)
{
    if (vsm.lightDir.w < 0.5)
        return 1.0;

    float NdotL = clamp(dot(N, L), 0.0, 1.0);
    float slope = sqrt(max(1.0 - NdotL * NdotL, 0.0)) / max(NdotL, 0.05);
    slope       = min(slope, 10.0);

    for (uint level = VsmSelectLevel(worldPos); level < kVsmLevelCount;
         ++level)
    {
        float texelWorld = vsm.levels[level].origin.z;
        vec3  receiver   = worldPos + N * (texelWorld * vsm.bias.x);
        float depth =
            dot(receiver, vsm.lightDir.xyz) -
            texelWorld * (vsm.bias.y + vsm.bias.z * slope);

        vec2  t    = VsmVirtualTexel(level, VsmLightXY(receiver)) - 0.5;
        ivec2 base = ivec2(floor(t)) - ivec2(1);
        vec2  f    = fract(t);

        // Encoding is monotonic and "empty" is the max value, so the test
        // runs on the encoded depths: lit when receiver <= occluder.
        uint receiverCode = VsmEncodeDepth(depth);

        // 4x4 texel lit/shadowed grid around the sample.
        float lit[16];
        bool  resident = true;
        ivec2 firstPage = base >> int(kVsmPageShift);
        if (all(equal(firstPage, (base + 3) >> int(kVsmPageShift))))
        {
            // Common case: the block sits in one page. One page lookup,
            // four 2x2 gathers from the physical pool.
            if (!VsmLocalPageInWindow(firstPage))
                continue;
            uint entry = vsmPages[VsmEntryIndex(level, firstPage)];
            if ((entry & kVsmValid) == 0u)
                continue;
            vec2 invPool = 1.0 / vec2(textureSize(vsmPoolTex, 0));
            vec2 origin  = vec2(VsmPhysicalTexel(entry, base));
            for (int q = 0; q < 4; ++q)
            {
                ivec2 quad = ivec2((q & 1) * 2, (q >> 1) * 2);
                uvec4 g =
                    textureGather(vsmPoolTex, (origin + vec2(quad) + 1.0) *
                                                  invPool);
                // Gather order: (0,1) (1,1) (1,0) (0,0).
                int i = quad.y * 4 + quad.x;
                lit[i]     = receiverCode <= g.w ? 1.0 : 0.0;
                lit[i + 1] = receiverCode <= g.z ? 1.0 : 0.0;
                lit[i + 4] = receiverCode <= g.x ? 1.0 : 0.0;
                lit[i + 5] = receiverCode <= g.y ? 1.0 : 0.0;
            }
        }
        else
        {
            for (int y = 0; y < 4 && resident; ++y)
                for (int x = 0; x < 4; ++x)
                {
                    uint occ;
                    if (!VsmFetch(level, base + ivec2(x, y), occ))
                    {
                        resident = false;
                        break;
                    }
                    lit[y * 4 + x] = receiverCode <= occ ? 1.0 : 0.0;
                }
        }
        if (!resident)
            continue;

        // Sum of 3x3 bilinear PCF taps = separable tent weights.
        vec4 wx = vec4(1.0 - f.x, 2.0 - f.x, 1.0 + f.x, f.x);
        vec4 wy = vec4(1.0 - f.y, 2.0 - f.y, 1.0 + f.y, f.y);
        float sum = 0.0;
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                sum += lit[y * 4 + x] * wx[x] * wy[y];
        return sum / 9.0;
    }
    return 1.0;
}
#endif

#endif
