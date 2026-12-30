#ifndef PBR_COMMON_INC
#define PBR_COMMON_INC

const float PI = 3.14159265359;
const float kMinRoughness = 0.045;
// Largest radiance written to the HDR targets (16F / B10G11R11 overflow to
// infinity just above it).
const float kMaxHdrRadiance = 64000.0;
const vec3 kDielectricF0 = vec3(0.04);

vec3 srgbToLinear(vec3 c) {
    return pow(c, vec3(2.2));
}

vec3 linearToSrgb(vec3 c) {
    return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2));
}

// Diffuse weight of the analytical lights; the translucent pass lowers it.
#ifndef PBR_DIFFUSE_SCALE
#define PBR_DIFFUSE_SCALE 1.0
#endif

#endif
