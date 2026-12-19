#ifndef VSM_LOOKUP_INC
#define VSM_LOOKUP_INC

// Virtual shadow map addressing and sampling. Requires vsm.inc and the
// bindings it lists.

int VsmLevelPages(uint level)
{
    return vsmLevels[level].info.x;
}

bool VsmPageInLevel(uint level, ivec2 page)
{
    int pages = vsmLevels[level].info.x;
    return all(greaterThanEqual(page, ivec2(0))) &&
           all(lessThan(page, ivec2(pages)));
}

// Page-table index of a page of a level. The sun's levels scroll with the
// camera, so their slots wrap around absolute page coordinates.
uint VsmEntryIndex(uint level, ivec2 page)
{
    ivec4 info = vsmLevels[level].info;
    if (info.z == kVsmLevelDirectional)
    {
        ivec2 absPage = vsmLevels[level].originPage.xy + page;
        ivec2 slot    = absPage & ivec2(info.x - 1);
        return uint(info.y + slot.y * info.x + slot.x);
    }
    return uint(info.y + page.y * info.x + page.x);
}

ivec2 VsmPhysicalTexel(uint entry, ivec2 levelTexel)
{
    uint  phys = entry & kVsmPhysMask;
    uint  row  = vsm.info.y;
    ivec2 page = ivec2(int(phys % row), int(phys / row));
    return page * int(kVsmPageSize) +
           (levelTexel & ivec2(int(kVsmPageSize) - 1));
}

// Continuous texel coordinates of a world point in a level, in
// [0, pages * 128).
vec2 VsmLevelTexel(uint level, vec3 worldPos)
{
    vec4 clip = vsmLevels[level].viewProj * vec4(worldPos, 1.0);
    vec2 uv   = clip.xy / clip.w * 0.5 + 0.5;
    return uv * float(vsmLevels[level].info.x * int(kVsmPageSize));
}

// Depth stored in a level: distance along the sun direction, or the view
// depth of a local light's view.
float VsmLevelDepth(uint level, vec3 worldPos)
{
    if (vsmLevels[level].info.z == kVsmLevelDirectional)
        return dot(worldPos, vsm.lightDir.xyz);
    return dot(worldPos - vsmLevels[level].origin.xyz,
               vsmLevels[level].axis.xyz);
}

// World size of one texel of a level at a given stored depth.
float VsmTexelWorld(uint level, float depth)
{
    if (vsmLevels[level].info.z == kVsmLevelDirectional)
        return vsmLevels[level].origin.z;
    return 2.0 * max(depth, 1e-4) * vsmLevels[level].axis.w /
           float(vsmLevels[level].info.x * int(kVsmPageSize));
}

float VsmPixelWorld(vec3 worldPos)
{
    return max(length(worldPos - vsm.cameraPos.xyz), 1e-4) * vsm.cameraPos.w;
}

// Sun: coarsest clipmap level that still covers the point and whose texels
// are no bigger than the pixel footprint. Shared by marking and sampling.
uint VsmSelectLevel(vec3 worldPos)
{
    float dist = max(length(worldPos - vsm.cameraPos.xyz), 1e-4);
    // Window half-size minus one page of snapping slack.
    float coverHalf =
        vsmLevels[0].origin.w * (float(kVsmPagesPerAxis) * 0.5 - 1.0);
    int coverLevel = int(ceil(log2(max(dist / coverHalf, 1e-6))));
    int resLevel   = int(
        floor(log2(max(VsmPixelWorld(worldPos) / vsmLevels[0].origin.z, 1e-6))));
    return uint(clamp(max(coverLevel, resLevel), 0, int(kVsmLevelCount) - 1));
}

// Local light: the view (spot) or cube face (point) a point falls in, or
// kVsmNoView when the light has no virtual shadow map this frame.
uint VsmLocalView(uint lightId, float lightType, vec3 lightPos, vec3 worldPos)
{
    uint base = vsmLightViews[lightId];
    if (base >= vsm.limits.w || lightType >= 1.5)
        return base; // spot: one view
    vec3 d = worldPos - lightPos;
    vec3 a = abs(d);
    uint face;
    if (a.x >= a.y && a.x >= a.z)
        face = d.x >= 0.0 ? 0u : 1u;
    else if (a.y >= a.z)
        face = d.y >= 0.0 ? 2u : 3u;
    else
        face = d.z >= 0.0 ? 4u : 5u;
    return base + face;
}

uint VsmLocalLevel(uint view, uint mip)
{
    return kVsmLevelCount + view * kVsmLocalMips + mip;
}

// Mip of a local view whose texels best match the pixel footprint.
uint VsmSelectLocalMip(uint view, vec3 worldPos)
{
    uint  level0 = VsmLocalLevel(view, 0u);
    float depth  = VsmLevelDepth(level0, worldPos);
    float texel0 = VsmTexelWorld(level0, depth);
    int   mip    = int(floor(
        log2(max(VsmPixelWorld(worldPos) * vsm.lod.x / texel0, 1e-6))));
    return uint(clamp(mip, 0, int(kVsmLocalMips) - 1));
}

// Conservative footprint before the receiver normal offset. Keep the
// existing extra texel of slack for projection near the edge of local views.
float VsmMarkMargin()
{
    return vsm.bias.x + (vsm.control.w == kVsmHard ? 1.0 :
                         vsm.control.w == kVsmPcf2 ? 1.5 : 2.5);
}

#ifdef VSM_SAMPLING
// Occluder depth at one level texel, or false when its page is not
// resident.
bool VsmFetch(uint level, ivec2 texel, out uint encoded)
{
    encoded    = kVsmEmpty;
    ivec2 page = texel >> int(kVsmPageShift);
    if (!VsmPageInLevel(level, page))
        return false;
    uint entry = vsmPages[VsmEntryIndex(level, page)];
    if ((entry & kVsmValid) == 0u)
        return false;
    encoded = imageLoad(vsmPool, VsmPhysicalTexel(entry, texel)).r;
    return true;
}

// Resident physical page backing a page of a level, with the level's info
// already loaded.
bool VsmResidentEntry(uint level, ivec4 info, ivec2 page, out uint entry)
{
    entry = 0u;
    if (any(lessThan(page, ivec2(0))) ||
        any(greaterThanEqual(page, ivec2(info.x))))
        return false;
    uint index;
    if (info.z == kVsmLevelDirectional)
    {
        ivec2 slot =
            (vsmLevels[level].originPage.xy + page) & ivec2(info.x - 1);
        index = uint(info.y + slot.y * info.x + slot.x);
    }
    else
        index = uint(info.y + page.y * info.x + page.x);
    entry = vsmPages[index];
    return (entry & kVsmValid) != 0u;
}

// One depth comparison, bilinear PCF, or a 4x4 tent. Physical pages are
// unrelated at virtual boundaries, so only gather within a single page.
bool VsmFilter(uint level, vec2 t, uint receiverCode, out float visibility)
{
    visibility = 1.0;
    if (vsm.control.w == kVsmHard)
    {
        uint occ;
        if (!VsmFetch(level, ivec2(floor(t)), occ))
            return false;
        visibility = float(receiverCode <= occ);
        return true;
    }
    ivec4 info = vsmLevels[level].info;
    t -= 0.5;
    vec2 f       = fract(t);
    vec2 invPool = 1.0 / vec2(textureSize(vsmPoolTex, 0));

    if (vsm.control.w == kVsmPcf2)
    {
        ivec2 origin = ivec2(floor(t));
        ivec2 page = origin >> int(kVsmPageShift);
        vec4 taps;
        if (all(equal(page, (origin + 1) >> int(kVsmPageShift))))
        {
            uint entry;
            if (!VsmResidentEntry(level, info, page, entry))
                return false;
            vec2 uv = (vec2(VsmPhysicalTexel(entry, origin)) + 1.0) * invPool;
            taps = vec4(lessThanEqual(uvec4(receiverCode),
                                     textureGather(vsmPoolTex, uv).wzxy));
        }
        else
        {
            for (int i = 0; i < 4; ++i)
            {
                uint occ;
                if (!VsmFetch(level, origin + ivec2(i % 2, i / 2), occ))
                    return false;
                taps[i] = float(receiverCode <= occ);
            }
        }
        visibility = mix(mix(taps.x, taps.y, f.x),
                         mix(taps.z, taps.w, f.x), f.y);
        return true;
    }

    // Encoding is monotonic and "empty" is the max value, so the test runs
    // on encoded depths: lit when receiver <= occluder.

    // Sum of 3x3 bilinear taps = separable tent weights over 4x4 texels.
    ivec2 base = ivec2(floor(t)) - ivec2(1);
    vec4  wx   = vec4(1.0 - f.x, 2.0 - f.x, 1.0 + f.x, f.x);
    vec4  wy   = vec4(1.0 - f.y, 2.0 - f.y, 1.0 + f.y, f.y);
    float sum  = 0.0;
    ivec2 firstPage = base >> int(kVsmPageShift);
    if (all(equal(firstPage, (base + 3) >> int(kVsmPageShift))))
    {
        // Common case: the block sits in one page. One page lookup, four
        // 2x2 gathers from the physical pool.
        uint entry;
        if (!VsmResidentEntry(level, info, firstPage, entry))
            return false;
        vec2  uv0 = (vec2(VsmPhysicalTexel(entry, base)) + 1.0) * invPool;
        vec2  d   = 2.0 * invPool;
        uvec4 rc  = uvec4(receiverCode);
        // Gather order: (0,1) (1,1) (1,0) (0,0).
        vec4 q00 = vec4(lessThanEqual(rc, textureGather(vsmPoolTex, uv0)));
        vec4 q10 = vec4(lessThanEqual(
            rc, textureGather(vsmPoolTex, uv0 + vec2(d.x, 0.0))));
        vec4 q01 = vec4(lessThanEqual(
            rc, textureGather(vsmPoolTex, uv0 + vec2(0.0, d.y))));
        vec4 q11 =
            vec4(lessThanEqual(rc, textureGather(vsmPoolTex, uv0 + d)));
        sum = dot(vec4(q00.w, q00.z, q10.w, q10.z), wx) * wy.x +
              dot(vec4(q00.x, q00.y, q10.x, q10.y), wx) * wy.y +
              dot(vec4(q01.w, q01.z, q11.w, q11.z), wx) * wy.z +
              dot(vec4(q01.x, q01.y, q11.x, q11.y), wx) * wy.w;
    }
    else
    {
        for (int y = 0; y < 4; ++y)
        {
            vec4 row;
            for (int x = 0; x < 4; ++x)
            {
                uint occ;
                if (!VsmFetch(level, base + ivec2(x, y), occ))
                    return false;
                row[x] = receiverCode <= occ ? 1.0 : 0.0;
            }
            sum += dot(row, wx) * wy[y];
        }
    }
    visibility = sum / 9.0;
    return true;
}

float VsmSlope(vec3 N, vec3 L)
{
    float NdotL = clamp(dot(N, L), 0.0, 1.0);
    float slope = sqrt(max(1.0 - NdotL * NdotL, 0.0)) / max(NdotL, 0.05);
    return min(slope, 10.0);
}

// Visibility of one level at a receiver, with normal-offset and
// slope-scaled depth bias in that level's texel size.
bool VsmSampleLevel(uint level, vec3 worldPos, vec3 N, float slope,
                    out float visibility)
{
    float texelWorld =
        VsmTexelWorld(level, VsmLevelDepth(level, worldPos));
    vec3  receiver = worldPos + N * (texelWorld * vsm.bias.x);
    float depth    = VsmLevelDepth(level, receiver) -
                  texelWorld * (vsm.bias.y + vsm.bias.z * slope);
    return VsmFilter(level, VsmLevelTexel(level, receiver),
                     VsmEncodeDepth(depth), visibility);
}

// Sun visibility in [0, 1]; 1 when no level has the needed pages.
float SampleVsmShadow(vec3 worldPos, vec3 N, vec3 L)
{
    if (vsm.lightDir.w < 0.5)
        return 1.0;
    float slope = VsmSlope(N, L);
    for (uint level = VsmSelectLevel(worldPos); level < kVsmLevelCount;
         ++level)
    {
        float visibility;
        if (VsmSampleLevel(level, worldPos, N, slope, visibility))
            return visibility;
    }
    return 1.0;
}

// Spot / point visibility through one local view; falls back to coarser
// mips when pages are missing, 1 outside the view. Projects once: the
// normal offset is a linear delta in clip space, and mips only rescale the
// texel coordinates.
float SampleVsmLocalShadow(uint view, vec3 worldPos, vec3 N, vec3 L)
{
    uint  level0  = VsmLocalLevel(view, 0u);
    mat4  vp      = vsmLevels[level0].viewProj;
    ivec4 info    = vsmLevels[level0].info;
    float tanHalf = vsmLevels[level0].axis.w;
    if ((info.w & kVsmLevelInactive) != 0)
        return 1.0;
    vec4 clip = vp * vec4(worldPos, 1.0);
    if (clip.w <= 0.0 || any(greaterThan(abs(clip.xy), vec2(clip.w))))
        return 1.0;

    float size0  = float(info.x * int(kVsmPageSize));
    float texel0 = 2.0 * clip.w * tanHalf / size0;
    int   mip    = clamp(
        int(floor(log2(
            max(VsmPixelWorld(worldPos) * vsm.lod.x / texel0, 1e-6)))),
        0,
        int(kVsmLocalMips) - 1);
    vec4  clipN = vp * vec4(N, 0.0);
    float slope = VsmSlope(N, L);
    for (; mip < int(kVsmLocalMips); ++mip)
    {
        float texelWorld = texel0 * float(1 << mip);
        // Receiver pushed along the normal by bias.x texels.
        vec4  rc    = clip + clipN * (texelWorld * vsm.bias.x);
        float depth = rc.w - texelWorld * (vsm.bias.y + vsm.bias.z * slope);
        vec2  t     = (rc.xy / rc.w * 0.5 + 0.5) * (size0 / float(1 << mip));
        float visibility;
        if (VsmFilter(level0 + uint(mip), t, VsmEncodeDepth(depth),
                      visibility))
            return visibility;
    }
    return 1.0;
}
#endif

#endif
