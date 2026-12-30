#pragma once

#include "Freya/Asset/Vertex.hpp"

#include <cstdint>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Set Vertex::tangentSign from the UV orientation of the triangles.
     *
     * The bitangent must follow increasing v, the normal map's +y. Assimp's
     * mBitangents cannot tell: it points along -v when Assimp computes it and
     * along +v when it comes from a glTF TANGENT attribute.
     */
    inline void ComputeTangentSigns(std::vector<Vertex>&              vertices,
                                    const std::vector<std::uint32_t>& indices)
    {
        std::vector<float> votes(vertices.size(), 0.0f);
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            const Vertex& a = vertices[indices[i]];
            const Vertex& b = vertices[indices[i + 1]];
            const Vertex& c = vertices[indices[i + 2]];

            const Vec3 face =
                Cross(b.position - a.position, c.position - a.position);
            const Vec2  s  = b.texCoord - a.texCoord;
            const Vec2  t  = c.texCoord - a.texCoord;
            const float uv = s.x * t.y - s.y * t.x;

            for (std::size_t k = 0; k < 3; ++k)
            {
                const std::uint32_t v = indices[i + k];
                votes[v] += Dot(face, vertices[v].normal) < 0.0f ? -uv : uv;
            }
        }
        for (std::size_t v = 0; v < vertices.size(); ++v)
            vertices[v].tangentSign = votes[v] < 0.0f ? -1.0f : 1.0f;
    }
} // namespace FREYA_NAMESPACE
