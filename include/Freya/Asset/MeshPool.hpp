#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/AssetStats.hpp"
#include "Freya/Asset/Impostor.hpp"
#include "Freya/Asset/Material.hpp"
#include "Freya/Asset/Mesh.hpp"
#include "Freya/Asset/MeshLod.hpp"
#include "Freya/Asset/PreparedModel.hpp"
#include "Freya/Asset/SkinnedModel.hpp"
#include "Freya/Asset/SkinnedModelImport.hpp"
#include "Freya/Asset/Vertex.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    class Buffer;
    class CommandPool;
    class IndirectDrawSystem;
    class MeshPoolGpuAccess;

    enum class MaterialImport
    {
        Load,
        Skip
    };

    class FRA_API MeshPool
    {
      public:
        MeshPool(const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~MeshPool();

        MeshPool(const MeshPool&)            = delete;
        MeshPool& operator=(const MeshPool&) = delete;
        MeshPool(MeshPool&&) noexcept;
        MeshPool& operator=(MeshPool&&) noexcept;

        // Creating meshes and committing models is allowed on any thread. The
        // calls block until the GPU has the data, so load on a worker thread
        // to keep frames going; the handles may be drawn once they return.

        /// Upload geometry; auto-builds mesh LODs unless `lodOptions.enabled`
        /// is false. Material / UVs are unchanged — only index ranges differ.
        MeshHandle CreateMesh(const std::vector<Vertex>&        vertices,
                              const std::vector<std::uint32_t>& indices,
                              const MeshLodBuildOptions& lodOptions = {});

        /// Explicit LOD index sets (LOD0 first). Empty sets are skipped.
        /// Clamped to `kMaxLodsPerMesh`. Shares one vertex buffer.
        MeshHandle CreateMesh(
            const std::vector<Vertex>&                  vertices,
            std::span<const std::vector<std::uint32_t>> lodIndexSets);

        /**
         * @brief Upload a mesh with an explicit LOD chain.
         *
         * `lods` are the levels after LOD0 (`vertices` / `indices`), see
         * MeshLod. An empty list builds the automatic LODs. An impostor level
         * treats this mesh as the whole object.
         *
         * @return an invalid handle, with a logged reason, for a bad chain.
         */
        MeshHandle CreateMesh(const std::vector<Vertex>&        vertices,
                              const std::vector<std::uint32_t>& indices,
                              std::span<const MeshLod>          lods);
        MeshHandle CreateMesh(const std::vector<Vertex>&        vertices,
                              const std::vector<std::uint32_t>& indices,
                              std::initializer_list<MeshLod>    lods);

        /**
         * @brief Rewrite the vertices and indices of a live mesh in place.
         *
         * For meshes that change shape, such as edited terrain. The vertex
         * count, the number of LODs and the index count of each LOD must
         * match the mesh. Waits for the GPU to be idle, so keep it to edits.
         * Call it between frames or before EndScene of the frame.
         *
         * @return false when the handle is stale or a size differs.
         */
        bool UpdateMesh(
            MeshHandle mesh, const std::vector<Vertex>& vertices,
            std::span<const std::vector<std::uint32_t>> lodIndexSets);

        /// CPU-only import of a static model. Builds the vertex data and
        /// LOD index sets (meshoptimizer) but creates no GPU objects, so it
        /// may run off the GPU thread.
        [[nodiscard]] PreparedModel PrepareModelFromFile(
            const std::string&         path,
            const MeshLodBuildOptions& lodOptions = {}) const;

        /// CPU-only import of a static model held in memory. `formatHint` is
        /// a file extension such as "glb" or "fbx". Only embedded textures
        /// resolve; external texture paths are skipped with a warning.
        [[nodiscard]] PreparedModel PrepareModelFromMemory(
            std::span<const std::byte> data, const std::string& formatHint,
            const MeshLodBuildOptions& lodOptions = {}) const;

        /// PrepareModelFromFile with an explicit LOD chain (see MeshLod).
        /// An impostor level is baked and set by CommitModel.
        [[nodiscard]] PreparedModel PrepareModelFromFile(
            const std::string& path, std::span<const MeshLod> lods) const;

        [[nodiscard]] PreparedModel PrepareModelFromMemory(
            std::span<const std::byte> data, const std::string& formatHint,
            std::span<const MeshLod> lods) const;

        /// GPU step: creates materials, textures and mesh LODs for a prepared
        /// model. Consumes `model`.
        std::vector<ModelSubmesh> CommitModel(PreparedModel&& model);

        /// Static model import; builds GPU mesh LODs via meshoptimizer.
        /// Equivalent to CommitModel(PrepareModelFromFile(path, lodOptions)).
        std::vector<ModelSubmesh> CreateModelFromFile(
            const std::string&         path,
            const MeshLodBuildOptions& lodOptions = {});

        /// Static model import from memory; see PrepareModelFromMemory.
        std::vector<ModelSubmesh> CreateModelFromMemory(
            std::span<const std::byte> data, const std::string& formatHint,
            const MeshLodBuildOptions& lodOptions = {});

        /// Static model import with an explicit LOD chain (see MeshLod).
        /// Returns no submeshes when the chain cannot be built.
        std::vector<ModelSubmesh> CreateModelFromFile(
            const std::string& path, std::span<const MeshLod> lods);
        std::vector<ModelSubmesh> CreateModelFromFile(
            const std::string& path, std::initializer_list<MeshLod> lods);
        std::vector<ModelSubmesh> CreateModelFromMemory(
            std::span<const std::byte> data, const std::string& formatHint,
            std::span<const MeshLod> lods);
        std::vector<ModelSubmesh> CreateModelFromMemory(
            std::span<const std::byte> data, const std::string& formatHint,
            std::initializer_list<MeshLod> lods);

        /// GPU step for a skinned import: materials and one mesh per submesh.
        /// Consumes `model`; an invalid model returns an empty SkinnedModel and
        /// logs its error.
        SkinnedModel CommitSkinnedModel(PreparedSkinnedModel&& model);

        /// Skip leaves submesh material handles empty and avoids loading
        /// textures when the application supplies all materials.
        SkinnedModel CommitSkinnedModel(PreparedSkinnedModel&& model,
                                        MaterialImport         materials);

        /// Skinned import. Equivalent to
        /// CommitSkinnedModel(PrepareSkinnedModelFromFile(path, options)).
        /// Mesh LODs are off by default (see SkinnedImportOptions).
        SkinnedModel CreateSkinnedModelFromFile(
            const std::string& path, const SkinnedImportOptions& options = {});

        /// Skinned import with an explicit LOD chain (see
        /// SkinnedImportOptions::lods). An empty list keeps the default.
        SkinnedModel CreateSkinnedModelFromFile(const std::string&       path,
                                                std::span<const MeshLod> lods);
        SkinnedModel CreateSkinnedModelFromFile(
            const std::string& path, std::initializer_list<MeshLod> lods);

        /**
         * @brief Draw an object as its impostor when it is small on screen.
         *
         * `meshes` are all the parts of the object, the ones `atlas` was
         * baked from, with identity bake transforms. The first one draws the
         * quad: give it an opaque or mask material, and instance every part
         * with the same transform. Below `pixelSize` (the screen-space
         * diameter the mesh LODs use) the camera view replaces the parts
         * with the impostor; shadows and picking keep the meshes. Replaces
         * any previous impostor of these meshes. The atlas textures must
         * stay alive until ClearImpostor or Destroy.
         *
         * @return false when a handle is stale, the atlas does not match the
         * meshes' bounds or the impostor table is full.
         */
        bool SetImpostor(std::span<const MeshHandle> meshes,
                         const ImpostorAtlas& atlas, float pixelSize = 24.0f);

        /// Removes the impostor of the object `mesh` is part of, if any.
        void ClearImpostor(MeshHandle mesh);

        [[nodiscard]] bool Contains(MeshHandle mesh) const;

        [[nodiscard]] Mesh GetMesh(MeshHandle mesh) const;

        [[nodiscard]] std::uint32_t GetMeshCount() const;

        /// Live mesh count and bytes of vertex and LOD index ranges.
        /// Walks the live meshes, so keep it off per-draw paths.
        [[nodiscard]] PoolStats GetStats() const;

        void Destroy(MeshHandle mesh);

      private:
        friend class IndirectDrawSystem;
        friend class MeshPoolGpuAccess;

        void applyImpostorLevel(std::span<const ImpostorBakePart> parts,
                                const MeshLod&                    level);

        void BindGeometry(const skr::Arc<CommandPool>& commandPool) const;

        [[nodiscard]] const skr::Arc<Buffer>& GetVertexBuffer() const;
        [[nodiscard]] const skr::Arc<Buffer>& GetIndexBuffer() const;

        void Draw(const skr::Arc<CommandPool>& commandPool, MeshHandle mesh);

        void DrawInstanced(const skr::Arc<CommandPool>& commandPool,
                           MeshHandle mesh, size_t instanceCount,
                           size_t firstInstance = 0);

        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
