#ifndef LIGHT_DATA_INC
#define LIGHT_DATA_INC

// One analytical light, std430. Mirrors fra::GpuLight
// (src/Freya/Core/Vulkan/UniformBuffer.hpp). LightService packs the
// unbounded lights (directional, area) first: [0, globalLightCount) are
// applied to every pixel, the rest (point, spot) are tile-culled.
struct GpuLight
{
    vec4 positionType;   // xyz position / area center, w LightType
    vec4 colorRadius;    // rgb color, w radius (attenuation scale)
    vec4 directionInner; // xyz direction (area: normal), w cos(inner)
    vec4 outerIntensity; // x cos(outer) (area: halfWidth), y intensity,
                         // z area halfHeight, w castShadows
    vec4 tangentRange;   // xyz area tangent, w influence range (0 = inf)
    vec4 idPad;          // x stable light id (LightHandle index)
};

// Screen tiles written by DeferredCompressed/light_cull.comp. Each tile is
// kLightTileStride uints: [0] = count, then light indices packed two per
// uint (low half first).
const uint kLightTileSize     = 16u;
const uint kMaxLightsPerTile  = 256u;
const uint kLightTileStride   = 1u + kMaxLightsPerTile / 2u;

uint LightTileBase(uvec2 pixel, uint tileCountX)
{
    uvec2 tile = pixel / kLightTileSize;
    return (tile.y * tileCountX + tile.x) * kLightTileStride;
}

#endif
