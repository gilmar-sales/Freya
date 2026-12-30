// Local reflection probes with box parallax correction (Lagarde, "Local
// Image-based Lighting With Parallax-corrected Cubemap", 2012).
// Define FREYA_PROBE_SET, FREYA_PROBE_MAPS_BINDING and
// FREYA_PROBE_BLOCK_BINDING, and declare samplerCube prefilterMap, first.
#ifndef PROBES_INC
#define PROBES_INC

struct ReflectionProbe
{
    vec4 position; // w = intensity, 0 = unused slot
    vec4 boxMin;   // w = blend distance
    vec4 boxMax;
};

layout(set = FREYA_PROBE_SET, binding = FREYA_PROBE_MAPS_BINDING)
    uniform samplerCube probeMaps[4];
layout(std140, set = FREYA_PROBE_SET, binding = FREYA_PROBE_BLOCK_BINDING)
    uniform ReflectionProbeBlock {
    ReflectionProbe items[4];
}
reflectionProbes;

// Constant indices: dynamic indexing of sampler arrays is an optional feature.
vec3 SampleProbeMap(int slot, vec3 direction, float roughness) {
#define FREYA_SAMPLE_PROBE(i)                                                 \
    textureLod(probeMaps[i], direction,                                       \
               roughness * float(textureQueryLevels(probeMaps[i]) - 1))       \
        .rgb
    if (slot == 0)
        return FREYA_SAMPLE_PROBE(0);
    if (slot == 1)
        return FREYA_SAMPLE_PROBE(1);
    if (slot == 2)
        return FREYA_SAMPLE_PROBE(2);
    return FREYA_SAMPLE_PROBE(3);
#undef FREYA_SAMPLE_PROBE
}

// Prefiltered radiance arriving at worldPos along R: from the probes whose box
// holds the point, the global environment for what they leave. Earlier slots
// cover later ones.
vec3 SamplePrefiltered(vec3 worldPos, vec3 R, float roughness) {
    vec3 result = vec3(0.0);
    float remaining = 1.0;
    for (int i = 0; i < 4 && remaining > 0.0; ++i) {
        ReflectionProbe probe = reflectionProbes.items[i];
        if (probe.position.w <= 0.0)
            continue;

        vec3 inside = min(worldPos - probe.boxMin.xyz,
                          probe.boxMax.xyz - worldPos);
        float depth = min(inside.x, min(inside.y, inside.z));
        if (depth < 0.0)
            continue;
        float weight =
            remaining * clamp(depth / max(probe.boxMin.w, 1e-4), 0.0, 1.0);

        // Where the ray leaves the box, seen from the capture point.
        vec3 safeR = mix(R, vec3(1e-5), lessThan(abs(R), vec3(1e-5)));
        vec3 exits = max((probe.boxMax.xyz - worldPos) / safeR,
                         (probe.boxMin.xyz - worldPos) / safeR);
        float t = min(exits.x, min(exits.y, exits.z));
        vec3 direction = worldPos + R * t - probe.position.xyz;

        result += SampleProbeMap(i, direction, roughness) *
                  probe.position.w * weight;
        remaining -= weight;
    }
    if (remaining > 0.0) {
        float maxLod = float(textureQueryLevels(prefilterMap) - 1);
        result +=
            textureLod(prefilterMap, R, roughness * maxLod).rgb * remaining;
    }
    return result;
}

#endif
