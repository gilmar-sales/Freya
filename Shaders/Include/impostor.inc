#ifndef IMPOSTOR_INC
#define IMPOSTOR_INC

// Must match ImpostorInfo (C++) and Freya/Asset/Impostor.hpp.

struct ImpostorInfo {
    vec4  aabbMin;  // w = switch size in pixels
    vec4  aabbMax;  // w = frame half extent
    vec4  sphere;   // xyz centre, w radius
    uvec4 textures; // albedo, normalDepth, material, gridSize
    uvec4 params;   // x = hemisphere
};

float ImpostorSign(float v) { return v >= 0.0 ? 1.0 : -1.0; }

vec2 ImpostorEncodeDirection(vec3 d, bool hemisphere)
{
    if (hemisphere)
        d.y = max(d.y, 0.0);
    float norm = abs(d.x) + abs(d.y) + abs(d.z);
    if (norm <= 0.0)
        return vec2(0.5);
    d /= norm;
    vec2 p = d.xz;
    if (hemisphere)
        p = vec2(d.x + d.z, d.z - d.x);
    else if (d.y < 0.0)
        p = vec2((1.0 - abs(d.z)) * ImpostorSign(d.x),
                 (1.0 - abs(d.x)) * ImpostorSign(d.z));
    return p * 0.5 + 0.5;
}

vec3 ImpostorDecodeDirection(vec2 uv, bool hemisphere)
{
    vec2 p = uv * 2.0 - 1.0;
    if (hemisphere)
    {
        float x = (p.x - p.y) * 0.5;
        float z = (p.x + p.y) * 0.5;
        return normalize(vec3(x, max(0.0, 1.0 - abs(x) - abs(z)), z));
    }
    float y = 1.0 - abs(p.x) - abs(p.y);
    if (y < 0.0)
        p = vec2((1.0 - abs(p.y)) * ImpostorSign(p.x),
                 (1.0 - abs(p.x)) * ImpostorSign(p.y));
    return normalize(vec3(p.x, y, p.y));
}

void ImpostorFrameBasis(vec3 d, out vec3 right, out vec3 up)
{
    vec3 reference = abs(d.y) > 0.999 ? vec3(0.0, 0.0, -1.0)
                                      : vec3(0.0, 1.0, 0.0);
    right = normalize(cross(reference, d));
    up    = cross(d, right);
}

#endif
