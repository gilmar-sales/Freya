#pragma once

#include "Freya/Scene/AssetHandle.hpp"

#include <compare>
#include <cstdint>
#include <string>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Mesh record in the global mega geometry buffers.
     *
     * All meshes share one vertex and one uint32 index buffer. LOD ranges are
     * indexed via `lodBase` / `lodCount` into MeshPool's LOD table.
     */
    struct Mesh
    {
        std::uint32_t vertexBufferOffset = 0; ///< Byte offset in mega VBO
        std::uint32_t indexBufferOffset  = 0; ///< Byte offset of LOD0 indices
        std::uint32_t firstIndex         = 0; ///< LOD0 index units for MDI
        std::int32_t  vertexOffset       = 0; ///< Vertex units for MDI
        std::uint32_t indexCount         = 0; ///< LOD0 index count
        std::uint32_t lodCount           = 1;
        std::uint32_t lodBase            = 0; ///< Index into MeshLodInfo table

        Vec3 aabbMin { 0.0f };
        Vec3 aabbMax { 0.0f };
        /// True when AABBs were inflated for skinned cull conservatism.
        bool skinned = false;
        /// Vertices in this mesh's range of the shared vertex buffer.
        std::uint32_t vertexCount = 0;
        /// 1-based impostor of the object this mesh is part of, 0 = none.
        std::uint32_t impostor = 0;
        /// This mesh draws the impostor of its object.
        bool impostorOwner = false;
    };

    /**
     * @brief One mesh plus the material imported with it from a model file.
     *
     * The trailing fields are filled by skinned imports only. Static imports
     * leave them at their defaults, which mean "static, drawn untransformed".
     */
    struct ModelSubmesh
    {
        MeshHandle     mesh {};
        MaterialHandle material {};

        /// Name of the source mesh in the file (skinned imports). Assimp
        /// suffixes each primitive of a multi-primitive mesh, e.g. "Body-0".
        /// Use the node name to identify the mesh as a whole.
        std::string name;
        /// Index into SkinnedModel::nodes of the node that references this
        /// mesh, or -1 when the import has no node graph.
        std::int32_t node = -1;
        /// True when vertices are deformed by the skeleton palette. False for
        /// rigid meshes, which must be placed with SubmeshModelTransform.
        bool skinned = false;
        /// Joint whose animated global transform places a rigid mesh, or -1
        /// when the mesh has no joint ancestor. Always -1 for skinned meshes.
        std::int32_t attachJoint = -1;
        /// Rigid placement relative to `attachJoint` (or to the scene root
        /// when `attachJoint` is -1). Identity for skinned meshes.
        Mat4 attachTransform { 1.f };
    };

} // namespace FREYA_NAMESPACE
