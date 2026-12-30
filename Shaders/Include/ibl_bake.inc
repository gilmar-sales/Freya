// Shared by the environment bake passes.

const float kPi = 3.14159265359;

layout(local_size_x = 8, local_size_y = 8) in;

// Direction through a cube face texel, in the Vulkan face order. Mirror of
// CubeFaceDirection (Internal/CubeFaceMath.hpp).
vec3 CubeFaceDirection(uint face, vec2 uv) {
    float sc = 2.0 * uv.x - 1.0;
    float tc = 2.0 * uv.y - 1.0;
    vec3 d;
    if (face == 0u)
        d = vec3(1.0, -tc, -sc);
    else if (face == 1u)
        d = vec3(-1.0, -tc, sc);
    else if (face == 2u)
        d = vec3(sc, 1.0, tc);
    else if (face == 3u)
        d = vec3(sc, -1.0, -tc);
    else if (face == 4u)
        d = vec3(sc, -tc, 1.0);
    else
        d = vec3(-sc, -tc, -1.0);
    return normalize(d);
}
