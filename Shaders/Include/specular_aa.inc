#ifndef SPECULAR_AA_INC
#define SPECULAR_AA_INC

// Geometric specular antialiasing (Tokuyoshi and Kaplanyan, JCGT 10(2) 2021,
// eq. 13): widen the GGX lobe by the variance of the normal inside the pixel,
// so a highlight smaller than a pixel does not flash as the camera moves.
// Fragment shaders only (screen derivatives).

const float kSpecularAaVariance = 0.15915494; // sigma^2 = 1 / (2 pi)
const float kSpecularAaMax      = 0.18;       // kappa, against overfiltering

// Share of 1 - |n|^2 put down to 8-bit storage and block compression.
const float kNormalVarianceFloor = 0.012;

// Squared roughness (alpha^2) to add for the normals a normal map sample
// averaged: the shorter the sample, the more they diverged (Toksvig 2005).
// 2 / kappa of the von Mises-Fisher lobe of that length (Han et al. 2007).
float NormalMapVariance(vec3 tangentNormal)
{
    float len  = clamp(length(tangentNormal), 0.1, 1.0);
    float len2 = len * len;
    return max(2.0 * (1.0 - len2) / (len * (3.0 - len2)) -
                   kNormalVarianceFloor,
               0.0);
}

// Perceptual roughness filtered over the pixel footprint. @p normal is the
// world-space unit normal the surface is shaded with, @p mapVariance what the
// normal map's mips averaged away.
float FilterRoughness(float roughness, vec3 normal, float mapVariance)
{
    vec3  du     = dFdx(normal);
    vec3  dv     = dFdy(normal);
    float kernel = min(2.0 * kSpecularAaVariance * (dot(du, du) + dot(dv, dv)),
                       kSpecularAaMax);
    float alpha  = roughness * roughness;
    return sqrt(sqrt(clamp(alpha * alpha + kernel + mapVariance, 0.0, 1.0)));
}

float FilterRoughness(float roughness, vec3 normal)
{
    return FilterRoughness(roughness, normal, 0.0);
}

#endif
