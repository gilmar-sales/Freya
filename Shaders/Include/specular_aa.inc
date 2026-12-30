#ifndef SPECULAR_AA_INC
#define SPECULAR_AA_INC

// Geometric specular antialiasing (Tokuyoshi and Kaplanyan, JCGT 10(2) 2021,
// eq. 13): widen the GGX lobe by the variance of the normal inside the pixel,
// so a highlight smaller than a pixel does not flash as the camera moves.
// Fragment shaders only (screen derivatives).

const float kSpecularAaVariance = 0.15915494; // sigma^2 = 1 / (2 pi)
const float kSpecularAaMax      = 0.18;       // kappa, against overfiltering

// Perceptual roughness filtered over the pixel footprint. @p normal is the
// world-space unit normal the surface is shaded with.
float FilterRoughness(float roughness, vec3 normal)
{
    vec3  du     = dFdx(normal);
    vec3  dv     = dFdy(normal);
    float kernel = min(2.0 * kSpecularAaVariance * (dot(du, du) + dot(dv, dv)),
                       kSpecularAaMax);
    float alpha  = roughness * roughness;
    return sqrt(sqrt(clamp(alpha * alpha + kernel, 0.0, 1.0)));
}

#endif
