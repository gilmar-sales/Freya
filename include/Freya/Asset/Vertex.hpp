#pragma once

#include "Freya/Config.hpp"

#include "Freya/Math/Math.hpp"

#include <cstddef>
namespace FREYA_NAMESPACE
{
    /**
     * @brief Vertex format with PBR attributes + optional skinning data.
     *
     * Static meshes leave `joints` at 0 and `weights` as (1,0,0,0). Skinned
     * draws still gate on instance `boneOffset != kNoSkin`.
     */
    struct Vertex
    {
        Vec3 position; ///< Position in 3D space
        Vec3 color;    ///< RGB color
        Vec3 normal;   ///< Normal vector
        Vec3 tangent;  ///< Tangent vector
        /// Bitangent is cross(normal, tangent) * tangentSign: -1 where the UVs
        /// are mirrored. Shaders read it with tangent as one vec4.
        float tangentSign = 1.0f;
        Vec2  texCoord; ///< UV coordinates
        UVec4 joints { 0 };
        Vec4  weights { 1.f, 0.f, 0.f, 0.f };
    };

    static_assert(offsetof(Vertex, tangentSign) ==
                  offsetof(Vertex, tangent) + sizeof(Vec3));

} // namespace FREYA_NAMESPACE
