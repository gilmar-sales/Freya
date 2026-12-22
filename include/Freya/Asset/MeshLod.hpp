#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/Vertex.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief CPU-side mesh LOD generation (meshoptimizer).
     *
     * All LODs share the same vertex buffer (UVs / normals / material
     * unchanged). The cull compute picks a LOD from screen-space diameter
     * (`CullPushConstants::lodPixelRef` / `lodStep`).
     */
    struct MeshLodBuildOptions
    {
        /// When false, only LOD0 (source indices) is kept.
        bool enabled = true;

        /// Index-count targets relative to LOD0, for LOD1..LOD3.
        /// Clamped to `kMaxLodsPerMesh - 1` entries; values must be in (0, 1).
        std::array<float, kMaxLodsPerMesh - 1> ratios { 0.22f, 0.08f, 0.03f };

        /// meshopt target error (relative). Higher = more aggressive.
        float targetError = 0.075f;

        /// Skip auto LODs when LOD0 has fewer indices than this.
        std::uint32_t minSourceIndices = 768;

        /// UV attribute weight for simplifyWithAttributes (texture
        /// preservation).
        float uvWeight = 1.0f;

        /// Normal attribute weight (shading continuity).
        float normalWeight = 0.5f;

        /// Allow collapses across attribute discontinuities (UV seams, hard
        /// edges). Without it, models with many seams stop far above the
        /// ratios.
        bool permissive = true;

        /// Remove small disconnected parts while simplifying.
        bool prune = true;

        /// Favour more regular triangles, at a small cost in accuracy.
        bool regularize = true;

        /// Keep vertices on open borders in place. Use it for meshes that
        /// are one piece of a larger surface; it limits how far they reduce
        /// and turns `prune` off.
        bool lockBorder = false;

        /// Model imports: keep vertices that two submeshes share in place, so
        /// pieces that pick different LODs do not open cracks. Submeshes that
        /// share vertices are not pruned.
        bool lockSubmeshBorders = true;
    };

    /**
     * @brief Build index buffers for LOD0..N sharing `vertices`.
     *
     * LOD0 is always a copy of `indices`. Further LODs are decimated with
     * meshoptimizer attribute-aware simplify (UV + normal weights) and the
     * `permissive`, `prune` and `regularize` options. A level that does not
     * remove at least 15% of the previous one is dropped.
     *
     * @param vertexLock Empty, or one entry per vertex: non-zero keeps that
     * vertex in place in every LOD (see BuildSharedVertexLocks). Any locked
     * vertex turns `prune` off.
     */
    [[nodiscard]] FRA_API std::vector<std::vector<std::uint32_t>>
    BuildMeshLodIndexSets(std::span<const Vertex>        vertices,
                          std::span<const std::uint32_t> indices,
                          const MeshLodBuildOptions&     options    = {},
                          std::span<const std::uint8_t>  vertexLock = {});

    /**
     * @brief Vertex locks for the pieces of one surface.
     *
     * Marks every vertex whose position also appears in another part. All
     * parts must be in the same space. Pass each result as `vertexLock` of
     * BuildMeshLodIndexSets. A part that shares nothing gets an empty lock.
     */
    [[nodiscard]] FRA_API std::vector<std::vector<std::uint8_t>>
    BuildSharedVertexLocks(std::span<const std::span<const Vertex>> parts);

} // namespace FREYA_NAMESPACE
