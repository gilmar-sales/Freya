#include "Freya/Terrain/TerrainData.hpp"

#include <algorithm>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    TerrainMesh TerrainData::BuildChunkMesh(const std::uint32_t cx,
                                            const std::uint32_t cz) const
    {
        if (cx >= ChunksPerSide() || cz >= ChunksPerSide())
            throw std::out_of_range("Terrain chunk");

        const auto last = mDesc.resolution - 1;
        const auto size = mDesc.chunkSize;
        const auto side = size + 1;
        const Vec2 step = Spacing();
        // Deep enough to close the gap between neighbouring LODs.
        const float skirt = std::max(step.x, step.y) * 4.0f + 0.5f;

        TerrainMesh mesh;
        mesh.vertices.reserve(side * side + 4 * size);
        for (std::uint32_t j = 0; j < side; ++j)
            for (std::uint32_t i = 0; i < side; ++i)
            {
                const auto  u     = cx * size + i;
                const auto  v     = cz * size + j;
                const auto  left  = u == 0 ? 0 : u - 1;
                const auto  back  = v == 0 ? 0 : v - 1;
                const auto  right = std::min(u + 1, last);
                const auto  front = std::min(v + 1, last);
                const float sx =
                    (mHeights[index(right, v)] - mHeights[index(left, v)]) /
                    (static_cast<float>(right - left) * step.x);
                const float sz =
                    (mHeights[index(u, front)] - mHeights[index(u, back)]) /
                    (static_cast<float>(front - back) * step.y);
                const Vec2 p = SamplePosition(u, v);

                Vertex vertex {};
                vertex.position = Vec3(p.x, mHeights[index(u, v)], p.y);
                vertex.color    = Vec3(1.0f);
                vertex.normal   = Normalize(Vec3(-sx, 1.0f, -sz));
                vertex.tangent  = Normalize(Vec3(1.0f, sx, 0.0f));
                vertex.texCoord =
                    Vec2(static_cast<float>(u), static_cast<float>(v));
                mesh.vertices.push_back(vertex);
            }

        // Border vertices in order around the chunk, each with a copy below.
        std::vector<std::uint32_t> border;
        border.reserve(4 * size);
        for (std::uint32_t i = 0; i < size; ++i)
            border.push_back(i);
        for (std::uint32_t j = 0; j < size; ++j)
            border.push_back(j * side + size);
        for (std::uint32_t i = 0; i < size; ++i)
            border.push_back(size * side + size - i);
        for (std::uint32_t j = 0; j < size; ++j)
            border.push_back((size - j) * side);

        const auto skirtBase = static_cast<std::uint32_t>(mesh.vertices.size());
        for (const auto top : border)
        {
            Vertex vertex = mesh.vertices[top];
            vertex.position.y -= skirt;
            mesh.vertices.push_back(vertex);
        }

        const auto ring = static_cast<std::uint32_t>(border.size());
        for (std::uint32_t lod = 0; lod < kTerrainChunkLods; ++lod)
        {
            const std::uint32_t stride = 1u << lod;
            if (size % stride != 0 || size / stride < 2)
                break;
            std::vector<std::uint32_t> indices;
            const auto                 quads = size / stride;
            indices.reserve((quads * quads + 4 * quads) * 6);

            for (std::uint32_t j = 0; j < size; j += stride)
                for (std::uint32_t i = 0; i < size; i += stride)
                {
                    std::uint32_t holes = 0;
                    for (std::uint32_t z = 0; z < stride; ++z)
                        for (std::uint32_t x = 0; x < stride; ++x)
                            holes +=
                                CellHole(cx * size + i + x, cz * size + j + z)
                                    ? 1
                                    : 0;
                    const auto a = j * side + i;
                    if (holes * 2 >= stride * stride && holes > 0)
                    {
                        // Degenerate, so the index count never changes.
                        indices.insert(indices.end(), 6, a);
                        continue;
                    }
                    const auto b = a + side * stride;
                    indices.insert(indices.end(), { a, b, b + stride, a,
                                                    b + stride, a + stride });
                }

            for (std::uint32_t k = 0; k < ring; k += stride)
            {
                const auto n = (k + stride) % ring;
                indices.insert(indices.end(),
                               { border[k], border[n], skirtBase + n, border[k],
                                 skirtBase + n, skirtBase + k });
            }
            mesh.lods.push_back(std::move(indices));
        }
        return mesh;
    }

} // namespace FREYA_NAMESPACE
