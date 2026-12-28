#ifndef CLOUD_REGIONS_INC
#define CLOUD_REGIONS_INC

// World anchored weather zones (CloudRegion). They do not drift with the wind:
// clouds form as they move into a zone and dissolve as they leave.

const int kMaxCloudRegions = 8;

struct CloudRegionData
{
    vec4 area;   // xy centre (world XZ), z radius, w falloff
    vec4 values; // x coverage, y density, z type
};

// Blends one region over the values at worldXZ.
void applyRegion(vec2 worldXZ, CloudRegionData r, inout float coverage,
                 inout float density, inout float type)
{
    float edge = r.area.z + max(r.area.w, 1.0);
    float w    = 1.0 - smoothstep(r.area.z, edge, distance(worldXZ, r.area.xy));
    coverage   = mix(coverage, r.values.x, w);
    density    = mix(density, r.values.y, w);
    type       = mix(type, r.values.z, w);
}

#endif
