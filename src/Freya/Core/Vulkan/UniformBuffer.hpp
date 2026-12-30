#pragma once

#include "Freya/Core/Limits.hpp"

#include <cstddef>
#include <cstdint>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    constexpr std::uint32_t MAX_LIGHTS          = kMaxLights;
    constexpr std::uint32_t MAX_SHADOW_CASCADES = kMaxShadowCascades;
    constexpr std::uint32_t MAX_SPOT_SHADOWS    = kMaxSpotShadows;
    constexpr std::uint32_t MAX_POINT_SHADOWS   = kMaxPointShadows;
    constexpr std::uint32_t MAX_MATERIAL_SETS   = kMaxMaterialSets;

    struct alignas(256) ProjectionUniformBuffer
    {
        alignas(64) Mat4 view;
        alignas(64) Mat4 projection;
        alignas(64) Vec4 ambientLight;
        alignas(64) Mat4 invViewProjection;
        alignas(64) Mat4 prevViewProjection;
        /// Current view-projection without the upscaler's sub-pixel jitter.
        /// Velocity is computed from it, so motion vectors carry no jitter.
        alignas(64) Mat4 unjitteredViewProjection { 1.0f };
        /// x: texture mip LOD bias of the upscaler (0 when off). y: 1 when the
        /// velocity includes the upscaler's jitter. zw: render size in pixels,
        /// the scale of the velocity. Read by the G-buffer and OIT vertex
        /// shaders.
        alignas(16) Vec4 renderParams {};
        /// Wind (Shaders/Include/wind.inc). xy unit direction XZ, z strength,
        /// w gust strength.
        alignas(16) Vec4 windParams {};
        /// xy distance the gusts travelled, zw the same one frame ago.
        alignas(16) Vec4 windOffset {};
        /// x gust size, y turbulence, z wind clock, w clock one frame ago.
        alignas(16) Vec4 windExtra {};
    };

    /// Per-frame light header (UBO). The lights themselves live in a
    /// GpuLight storage buffer next to it.
    struct alignas(256) LightUniformBuffer
    {
        alignas(16) Vec4 viewPosition;
        alignas(16) Vec4 cameraForward;
        std::uint32_t lightCount = 0;
        /// Lights [0, globalLightCount) are directional / area and reach
        /// every pixel; the rest are point / spot lights that get culled.
        std::uint32_t globalLightCount = 0;
        float         iblIntensity     = 0.7f;
        float         exposure         = 0.7f;
        /// x density, y heightFalloff, z baseHeight, w distanceStart.
        alignas(16) Vec4 fogParams {};
        /// rgb ambient in-scatter color, w sunInScatter.
        alignas(16) Vec4 fogColor {};
        /// 1 when RenderFlags::Fog is set; the fog terms are skipped otherwise.
        std::uint32_t fogEnabled = 0;
        /// Froxel volume: x 1 when RenderFlags::VolumetricFog is set, y near,
        /// z far (the last slice boundary), w slice count.
        alignas(16) Vec4 volumeParams {};
        /// Scale under which cel shading quantizes (1 in Relative windows).
        float celScale = 1.0f;
    };

    /// One packed light, std430. Mirrors Shaders/Include/light_data.inc.
    struct GpuLight
    {
        Vec4 positionType;   ///< xyz position, w LightType
        Vec4 colorRadius;    ///< rgb color, w radius (attenuation)
        Vec4 directionInner; ///< xyz direction, w cos(inner)
        /// x cos(outer) (area: halfWidth), y intensity, z area halfHeight,
        /// w castShadows
        Vec4 outerIntensity;
        Vec4 tangentRange; ///< xyz area tangent, w range (0 = inf)
        Vec4 idPad;        ///< x stable light id (LightHandle index)
    };

    static_assert(sizeof(GpuLight) == 96);

    /// Screen tile size and list capacity of the tiled light culling.
    /// Must match light_data.inc.
    constexpr std::uint32_t kLightTileSize    = 16;
    constexpr std::uint32_t kMaxLightsPerTile = 256;
    /// uints per tile: count + indices packed two per uint.
    constexpr std::uint32_t kLightTileStride = 1 + kMaxLightsPerTile / 2;

    static_assert(sizeof(ProjectionUniformBuffer) % 256 == 0,
                  "ProjectionUniformBuffer must be 256-byte aligned for UBO "
                  "ring offsets");
    static_assert(sizeof(LightUniformBuffer) % 256 == 0,
                  "LightUniformBuffer must be 256-byte aligned for UBO ring "
                  "offsets");
    // std140 offsets of the GLSL LightBuffer block (lighting_deferred.inc,
    // oit_accum.frag). Keep these in sync with the shaders.
    static_assert(offsetof(LightUniformBuffer, fogParams) == 48,
                  "LightUniformBuffer::fogParams offset");
    static_assert(offsetof(LightUniformBuffer, fogColor) == 64,
                  "LightUniformBuffer::fogColor offset");
    static_assert(offsetof(LightUniformBuffer, fogEnabled) == 80,
                  "LightUniformBuffer::fogEnabled offset");
    static_assert(offsetof(LightUniformBuffer, volumeParams) == 96,
                  "LightUniformBuffer::volumeParams offset");
    static_assert(offsetof(LightUniformBuffer, celScale) == 112,
                  "LightUniformBuffer::celScale offset");

} // namespace FREYA_NAMESPACE
