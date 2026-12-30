#ifndef MATERIAL_GPU_INC
#define MATERIAL_GPU_INC

const uint kBindlessWhiteTexture = 0u;
const uint kBindlessBlackTexture = 1u;

const uint kMaterialFlagPackedMR      = 1u;
const uint kMaterialFlagUnlit         = 2u;
const uint kMaterialFlagDoubleSided   = 4u;
const uint kMaterialFlagReceiveShadow = 8u;
// Set by MaterialPool when the normal map is BC5 (x and y only).
const uint kMaterialFlagTwoChannelNormal = 0x80000000u;
// The sampler already decoded these maps from sRGB.
const uint kMaterialFlagSrgbAlbedo   = 0x40000000u;
const uint kMaterialFlagSrgbEmissive = 0x20000000u;

// Linear color of a sampled albedo or emissive texel. Textures without the
// flag hold gamma-encoded values in a linear format.
vec3 DecodeColor(vec3 texel, uint materialFlags, uint srgbFlag) {
    return (materialFlags & srgbFlag) != 0u
        ? texel
        : pow(texel, vec3(2.2));
}

// Must match C++ MaterialGPU (std430, 256 bytes).
struct MaterialGPU
{
    uint  albedoIndex;
    uint  normalIndex;
    uint  roughnessIndex;
    uint  emissiveIndex;
    uint  metalnessIndex;
    uint  alphaMode; // 0 Opaque, 1 Mask, 2 Blend
    float clearcoat;
    float clearcoatRoughness;
    vec4  albedoFactor;
    vec4  emissiveFactor; // xyz emissive, w = aoFactor
    vec2  roughMetal;
    float materialId;
    float alphaCutoff;
    uint  occlusionIndex;
    uint  flags;
    float transmission;
    float ior;
    vec4  custom[8]; // kMaterialCustomParams; meaning is defined by the technique
    vec4  attenuation; // rgb color, w distance (0: tint at the surface)
    vec4  optics;      // x dielectric F0, y thickness (0: thin wall),
                       // z transmission map index
};

#endif
