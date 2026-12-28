#ifndef FOG_MATH_INC
#define FOG_MATH_INC

// Exponential height fog maths, shared by the geometry (fog.inc) and the sky
// (composing.frag). Mirrors src/Freya/Core/Lighting/FogMath.hpp.

const float kFogMaxExponent = 60.0;
const float kFogAnisotropy  = 0.6;

// Optical depth of density(y) = d * exp(-b * (y - h0)) over a view segment
// that starts at height originY, has vertical direction dirY and length
// `distance`.
float FogOpticalDepth(float density, float heightFalloff, float baseHeight,
                      float originY, float dirY, float distance)
{
    if (distance <= 0.0 || density <= 0.0)
        return 0.0;

    float a = density * exp(-heightFalloff * (originY - baseHeight));
    float x = clamp(heightFalloff * dirY * distance, -kFogMaxExponent,
                    kFogMaxExponent);
    float f = abs(x) < 1e-4 ? 1.0 - 0.5 * x : (1.0 - exp(-x)) / x;
    return a * distance * f;
}

// Henyey-Greenstein phase, normalised over the sphere. cosTheta is
// dot(viewRayDirection, towardLight).
float FogHenyeyGreenstein(float cosTheta, float g)
{
    float g2    = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * 3.14159265 * denom * sqrt(denom));
}

#endif
