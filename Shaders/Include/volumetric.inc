#ifndef VOLUMETRIC_INC
#define VOLUMETRIC_INC

// Froxel slice math shared by vol_inject.comp, vol_integrate.comp and the
// lighting pass. Mirrors src/Freya/Core/Lighting/VolumetricMath.hpp.
// Slices are exponential in view depth: slice i covers the depths between
// VolumeDepthAtSlice(i) and VolumeDepthAtSlice(i + 1).

// Continuous slice coordinate of a view depth, clamped to [0, slices].
float VolumeSliceFromDepth(float depth, float nearZ, float farZ, float slices)
{
    float d = clamp(depth, nearZ, farZ);
    return slices * log(d / nearZ) / log(farZ / nearZ);
}

// View depth at a continuous slice boundary.
float VolumeDepthAtSlice(float slice, float nearZ, float farZ, float slices)
{
    return nearZ * pow(farZ / nearZ, slice / slices);
}

// Texture w of a view depth. Texel i is centred at (i + 0.5) / slices.
float VolumeTexcoord(float depth, float nearZ, float farZ, float slices)
{
    return VolumeSliceFromDepth(depth, nearZ, farZ, slices) / slices;
}

// Unit direction of the ray through a screen pixel centre (uv in [0, 1]),
// oriented along the camera forward. Two depths of the same pixel give the
// ray without depending on the depth convention (reverse-Z or not); 0.25 and
// 0.75 stay finite for infinite projections too.
vec3 VolumeRayDir(vec2 uv, mat4 invViewProjection, vec3 forward)
{
    vec2 ndc = uv * 2.0 - 1.0;
    vec4 a   = invViewProjection * vec4(ndc, 0.25, 1.0);
    vec4 b   = invViewProjection * vec4(ndc, 0.75, 1.0);
    vec3 dir = normalize(b.xyz / b.w - a.xyz / a.w);
    return dot(dir, forward) < 0.0 ? -dir : dir;
}

#endif
