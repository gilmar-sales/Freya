#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/ImpostorBaker.hpp"
#include "Freya/Asset/Vertex.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <variant>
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

    /// Level decimated from LOD0. See MeshLodBuildOptions for the fields.
    struct MeshLodSimplify
    {
        /// Index-count target relative to LOD0, in (0, 1).
        float ratio        = 0.25f;
        float targetError  = 0.075f;
        float uvWeight     = 1.0f;
        float normalWeight = 0.5f;
        bool  permissive   = true;
        bool  prune        = true;
        bool  regularize   = true;
        bool  lockBorder   = false;
    };

    /// Pre-built level with its own vertices. Uses the material of LOD0.
    struct MeshLodGeometry
    {
        std::vector<Vertex>        vertices;
        std::vector<std::uint32_t> indices;
    };

    /// Pre-built level read from a model file (model imports only).
    struct MeshLodFile
    {
        std::string path;
    };

    /// Impostor quad as the last level: baked by Freya, or a ready atlas.
    struct MeshLodImpostor
    {
        /// Bakes the atlas when set; Freya then owns its textures.
        ImpostorBaker*      baker = nullptr;
        ImpostorBakeOptions options {};
        /// Material to bake with. Needed by CreateMesh; model imports use
        /// the materials of the file.
        MaterialHandle material {};
        /// Used when `baker` is null. The caller keeps the textures alive.
        ImpostorAtlas atlas {};
    };

    /**
     * @brief One level of detail after LOD0.
     *
     * A list of these is the whole chain: Freya adds no level of its own. An
     * empty list builds the automatic LODs of MeshLodBuildOptions.
     *
     * @code
     * meshPool->CreateMesh(vertices, indices,
     *     { MeshLod::Simplify({ .ratio = 0.4f }).Below(200.f),
     *       MeshLod::Geometry(lowVertices, lowIndices) });
     * @endcode
     */
    struct FRA_API MeshLod
    {
        std::variant<MeshLodSimplify, MeshLodGeometry, MeshLodFile,
                     MeshLodImpostor>
            source;

        /// Screen diameter (px) below which the level is used. 0 = derived
        /// from the previous level with WindowOptions::meshLodPixelRef and
        /// meshLodStep (24 px for an impostor).
        float screenSize = 0.0f;

        [[nodiscard]] static MeshLod Simplify(
            const MeshLodSimplify& settings = {});

        [[nodiscard]] static MeshLod Geometry(
            std::vector<Vertex> vertices, std::vector<std::uint32_t> indices);

        [[nodiscard]] static MeshLod File(std::string path);

        /// @p baker must live until the mesh or model is created. Baking
        /// needs the thread that owns the GPU (see ImpostorBaker::Bake).
        [[nodiscard]] static MeshLod Impostor(
            ImpostorBaker& baker, const ImpostorBakeOptions& options = {},
            MaterialHandle material = {});

        [[nodiscard]] static MeshLod Impostor(const ImpostorAtlas& atlas);

        /// The same level, used below @p pixels of screen diameter.
        [[nodiscard]] MeshLod Below(float pixels) const;
    };

    /// Geometry of a chain, ready to upload.
    struct MeshLodSet
    {
        /// LOD0 vertices followed by those of the Geometry levels.
        std::vector<Vertex>                     vertices;
        std::vector<std::vector<std::uint32_t>> lods;
        /// MeshLodInfo::screenSize of each entry of `lods`.
        std::vector<float> screenSizes;
        /// Simplify levels dropped for not reducing enough.
        std::vector<std::string> warnings;
    };

    /**
     * @brief CPU-side build of a chain. Impostor levels are only validated.
     *
     * Fails when there are more than `kMaxLodsPerMesh - 1` mesh levels, an
     * impostor is not last, explicit screen sizes do not decrease, a ratio or
     * geometry is invalid, or a File level was not resolved by an importer.
     */
    [[nodiscard]] FRA_API std::expected<MeshLodSet, std::string>
    BuildMeshLodSet(std::span<const Vertex>        vertices,
                    std::span<const std::uint32_t> indices,
                    std::span<const MeshLod>       chain,
                    std::span<const std::uint8_t>  vertexLock = {});

} // namespace FREYA_NAMESPACE
