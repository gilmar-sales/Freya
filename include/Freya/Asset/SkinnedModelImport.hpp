#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/MeshLod.hpp"
#include "Freya/Asset/SkinnedModel.hpp"
#include "Freya/Config.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Describes one mesh reference (a node that holds a mesh) during
     *        skinned import. Passed to SkinnedImportOptions::includeMesh.
     */
    struct SkinnedMeshInfo
    {
        /// Name of the node that references the mesh.
        std::string_view nodeName;
        /// Node names from the scene root to this node, joined by '/'.
        std::string_view nodePath;
        /// Name of the mesh in the file.
        std::string_view meshName;
        /// True when the mesh has bone weights (it is deformed by the skin).
        bool skinned = false;
    };

    /**
     * @brief Options for skinned model import.
     *
     * Implicitly constructible from MeshLodBuildOptions so that existing
     * calls such as CreateSkinnedModelFromFile(path, lodOptions) still
     * compile.
     */
    struct SkinnedImportOptions
    {
        /// Mesh LOD generation. Off by default for skinned meshes.
        MeshLodBuildOptions lodOptions { .enabled = false };

        /// Explicit LOD chain (see MeshLod). Replaces `lodOptions` when not
        /// empty. Impostor levels are rejected. File levels are read with
        /// the rig of the base model: their bones are found by name and
        /// must exist in it, in the same bind pose. The joint indices of
        /// Geometry levels refer to Description().skeleton.
        std::vector<MeshLod> lods;

        /// Decides whether a mesh reference is imported. An empty function
        /// imports every mesh. The filter never removes nodes, joints or
        /// transforms: the rig stays complete, and only mesh content is
        /// selected. Rejected meshes do not appear in `submeshes`.
        std::function<bool(const SkinnedMeshInfo&)> includeMesh;

        SkinnedImportOptions() = default;

        SkinnedImportOptions(const MeshLodBuildOptions& lod) : lodOptions(lod)
        {
        }
    };

    /**
     * @brief CPU-side result of a skinned import, ready to be committed.
     *
     * Produced by PrepareSkinnedModelFromFile, which reads the file and
     * builds the rig and vertex data without touching the GPU. Its
     * Description() can be inspected before committing. MeshPool's
     * CommitSkinnedModel then creates materials and meshes.
     *
     * Move-only. Committing consumes it.
     */
    class FRA_API PreparedSkinnedModel
    {
      public:
        /// Opaque import state; defined in SkinnedModelImport.cpp.
        struct Impl;

        PreparedSkinnedModel();
        ~PreparedSkinnedModel();
        PreparedSkinnedModel(PreparedSkinnedModel&& other) noexcept;
        PreparedSkinnedModel& operator=(PreparedSkinnedModel&& other) noexcept;
        PreparedSkinnedModel(const PreparedSkinnedModel&)            = delete;
        PreparedSkinnedModel& operator=(const PreparedSkinnedModel&) = delete;

        /// False for a failed import or a model already committed.
        [[nodiscard]] bool IsValid() const;

        /// Why the import failed. Empty when IsValid() is true.
        [[nodiscard]] std::string_view Error() const;

        /// Skeleton, clips, nodes and submesh placement. Submesh `mesh` and
        /// `material` handles are unset until committed. Empty when invalid.
        [[nodiscard]] const SkinnedModel& Description() const;

      private:
        friend class MeshPool;
        friend PreparedSkinnedModel PrepareSkinnedModelFromFile(
            const std::string& path, const SkinnedImportOptions& options);

        std::unique_ptr<Impl> mImpl;
    };

    /**
     * @brief CPU-only skinned import. Safe to call off the GPU thread.
     *
     * Reads the file and builds the skeleton (with inverse binds rebuilt from
     * the bind hierarchy), the node graph, the clips and each selected mesh's
     * vertex data. Rigid meshes get a placement relative to their nearest
     * joint ancestor. Fails when the file cannot be read or has no bones.
     */
    [[nodiscard]] FRA_API PreparedSkinnedModel PrepareSkinnedModelFromFile(
        const std::string& path, const SkinnedImportOptions& options = {});

} // namespace FREYA_NAMESPACE
