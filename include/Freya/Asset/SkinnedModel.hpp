#pragma once

#include "Freya/Asset/AnimationClip.hpp"
#include "Freya/Asset/Mesh.hpp"
#include "Freya/Asset/Skeleton.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief One node of the imported scene graph, in file order (parents
     *        before children).
     *
     * Every node of the file is kept, including nodes without geometry and
     * nodes that a filter excluded from mesh import. Their transforms are
     * part of the pose, so dropping them would move the rig.
     */
    struct ModelNode
    {
        std::string name;
        /// Index into SkinnedModel::nodes; -1 for the scene root.
        std::int32_t parent = -1;
        /// Rest transform relative to the parent node.
        Mat4 restLocal { 1.f };
        /// Skeleton joint index when this node is a joint, else -1. A joint's
        /// pose comes from its clip channel, not from `restLocal`.
        std::int32_t joint = -1;
        /// Indices into SkinnedModel::submeshes of the meshes this node
        /// references: one per primitive, in file order. A glTF mesh with
        /// several primitives therefore maps to several submeshes here.
        std::vector<std::uint32_t> submeshes;
    };

    /**
     * @brief Result of loading a skinned model file.
     *
     * Skeleton and clips describe the rig. `nodes` describes the hierarchy
     * that holds the meshes. Each submesh names its node and says how it is
     * placed: skinned submeshes use the skeleton palette, rigid submeshes use
     * SubmeshModelTransform with their attachment.
     */
    struct SkinnedModel
    {
        std::vector<ModelSubmesh>  submeshes;
        Skeleton                   skeleton;
        std::vector<AnimationClip> clips;
        std::vector<ModelNode>     nodes;
    };

} // namespace FREYA_NAMESPACE
