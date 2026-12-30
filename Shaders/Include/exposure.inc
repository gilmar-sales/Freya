#ifndef EXPOSURE_INC
#define EXPOSURE_INC

// Scene color is pre-exposed: every pass that writes radiance scales it by the
// frame's exposure first, so it fits the render target from a lamp to the sun.
// Requires kMaxHdrRadiance (pbr_common.inc) to be declared before.
vec3 PreExpose(vec3 radiance, float exposure)
{
    return clamp(radiance * exposure, vec3(0.0), vec3(kMaxHdrRadiance));
}

#endif
