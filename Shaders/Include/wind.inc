#ifndef WIND_INC
#define WIND_INC

// Foliage wind: GPU Gems 3 ch.16 style main bending plus detail flutter.
// Instance flags (inInstanceIds.z, packed by PackWind in Core/Atmosphere.hpp):
//   bits 8..15   weight, 0..255 (0 = no wind, returns the position unchanged)
//   bits 16..31  pivot height above the plant base, centimetres
// Uniforms are passed in (see ProjectionUniformBuffer) so this file does not
// depend on a block name. No textures, no sin(): hashes are integer only.

// Integer hash of a lattice point, full 32-bit output.
uint windHash(uvec2 p)
{
    uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u;
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return h;
}

// Random value in 0..1 at a lattice point.
float windLattice(ivec2 c)
{
    return float(windHash(uvec2(c)) >> 8u) * (1.0 / 16777215.0);
}

// Smooth 2D value noise in 0..1.
float windNoise(vec2 p)
{
    vec2  i = floor(p);
    vec2  f = p - i;
    vec2  u = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i);
    float a = windLattice(c);
    float b = windLattice(c + ivec2(1, 0));
    float d = windLattice(c + ivec2(0, 1));
    float e = windLattice(c + ivec2(1, 1));
    return mix(mix(a, b, u.x), mix(d, e, u.x), u.y);
}

// Periodic smooth wave in -1..1, period 1: a triangle wave pushed through
// smoothstep, so it has no sin() and no kinks at the peaks.
float windWave(float x)
{
    float t = abs(fract(x) * 2.0 - 1.0);
    t = t * t * (3.0 - 2.0 * t);
    return t * 2.0 - 1.0;
}

// Analysed foliage (Vertex::weights, rigid meshes only; see FoliageAnalysis.hpp):
//   w < -1.5   static model: never moves
//   w < -0.5   analysed. y = 0 (trunk, branch, rooted base) gets kTrunkShare of
//              the main bending and no flutter. y > 0 (leaf card, blade tip)
//              gets the branch's bending at that height plus at most kLeafSlack
//              of extra reach, plus a per-card motion (phase weights.z).
//   otherwise  unanalysed (generated grass, primitives): the original path.
const float kTrunkShare = 0.25;
const float kLeafSlack  = 0.04; // metres: max extra reach of a leaf over its branch

// World position after wind.
//   worldPos       position after skinning and the model matrix
//   instanceOrigin model translation (inModel[3].xyz, or inPrevModel[3].xyz)
//   flags          inInstanceIds.z
//   windParams     xy direction (XZ), z strength (m), w gust strength 0..1
//   offset         distance the gusts travelled (windOffset.xy, or .zw for the
//                  previous frame)
//   windExtra      x gust size (m), y turbulence 0..1
//   clock          wind clock in seconds (windExtra.z, or .w for the previous
//                  frame)
//   weights        Vertex::weights (the shader's inWeights). The caller passes
//                  vec4(0) for skinned instances: bone weights are not foliage
//                  data, so the path is the unanalysed one.
// Vertices at or below the plant base do not move. The result is exact
// worldPos when weight or strength is 0.
vec3 windDisplace(vec3 worldPos, vec3 instanceOrigin, uint flags,
                  vec4 windParams, vec2 offset, vec4 windExtra, float clock,
                  vec4 weights)
{
    float weight = float((flags >> 8u) & 255u) / 255.0;
    if (weight == 0.0 || windParams.z <= 0.0)
        return worldPos;

    float baseY = instanceOrigin.y - float(flags >> 16u) * 0.01;
    float h     = max(worldPos.y - baseY, 0.0);
    if (h <= 0.0)
        return worldPos;

    // Per-plant terms use the plant XZ only, so every part of one plant
    // shares the same phase and gusts.
    vec2  plant    = instanceOrigin.xz;
    vec2  dir      = windParams.xy;
    vec2  side     = vec2(-dir.y, dir.x);
    float strength = windParams.z * weight;

    float gustSize = max(windExtra.x, 0.5);
    float gust     = windNoise((plant - offset) / gustSize) * 2.0 - 1.0;
    float phase    = windNoise(plant * 0.5) * 4.0;

    float sway     = windWave(clock * 0.6 + phase);
    float sideSway = windWave(clock * 0.8 + phase * 1.7 + 0.25);

    // Main bending. Cantilever-like near the root, linear for tall plants,
    // equal to 1 at h = 1 so strength reads as metres for a 1 m plant.
    float bend  = h * h / (h + 1.0) * 2.0;
    float along = strength * (1.0 + windParams.w * gust + 0.15 * sway);
    vec2  horiz = (dir * along + side * (along * 0.25 * sideSway)) * bend;

    if (weights.w < -0.5)
    {
        if (weights.w < -1.5)
            return worldPos;

        // Same cap as the unanalysed path, applied to the full bending.
        float maxHa = 0.5 * h;
        horiz *= min(1.0, maxHa / max(length(horiz), 1e-6));

        vec2 trunk = horiz * kTrunkShare;
        if (weights.y <= 0.0)
        {
            // Trunk, branch or rooted base: slow main bending, no flutter.
            float liftT = dot(trunk, trunk) / (2.0 * max(h, 0.1));
            return worldPos + vec3(trunk.x, -liftT, trunk.y);
        }

        // Leaf: branch bending at this height, plus up to kLeafSlack of the
        // rest of the full bending, so a card on a 5 m branch stays within
        // 4 cm of it. Blades near the ground keep the full bending.
        vec2  extra = horiz - trunk;
        float el    = length(extra);
        vec2  leaf  = trunk + extra * min(1.0, kLeafSlack / max(el, 1e-6));

        // Card motion. k scales with strength (0.08 m is the reference, 4..8 cm
        // peak), instance weight (in strength) and the leaf weight; gusts
        // raise it by up to 60%. The card moves as one piece: all vertices
        // share the phase weights.z and only the weight changes it.
        float k  = strength / 0.08 * weights.y *
                   (1.0 + 0.6 * windParams.w * (0.5 + 0.5 * gust));
        float wA = windWave(clock * 1.5 + weights.z);
        float wB = windWave(clock * 1.1 + weights.z * 2.3 + 0.5);
        vec2  card = dir * (0.04 * k * wA) + side * (0.02 * k * wB);
        float up   = 0.015 * k * wA;

        vec2  move = leaf + card;
        float lift = dot(leaf, leaf) / (2.0 * max(h, 0.1));
        return worldPos + vec3(move.x, up - lift, move.y);
    }

    // Detail flutter for leaves and blade tips, faster and phased per point.
    float turb    = clamp(windExtra.y, 0.0, 1.0);
    float flutAmp = turb * strength * clamp(h, 0.0, 1.0) * 0.25;
    float fA = windWave(dot(worldPos, vec3(3.1, 2.3, 1.7)) + clock * 3.0);
    float fB = windWave(dot(worldPos, vec3(2.7, 3.7, 2.9)) - clock * 2.3);
    horiz += dir * (flutAmp * fA);
    float vertical = flutAmp * fB * 0.5;

    // Cap the horizontal reach at half the height so tall plants do not fold.
    float maxH = 0.5 * h;
    horiz *= min(1.0, maxH / max(length(horiz), 1e-6));

    // Keep the blade length: a sideways shift lowers the point by the
    // arc-length difference, so the part bends instead of stretching.
    float lift = (dot(horiz, horiz) + vertical * vertical) /
                 (2.0 * max(h, 0.1));

    return worldPos + vec3(horiz.x, vertical - lift, horiz.y);
}

#endif
