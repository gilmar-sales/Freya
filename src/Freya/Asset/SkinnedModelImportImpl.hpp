#pragma once

#include "Freya/Asset/AssimpImport.hpp"
#include "Freya/Asset/MeshLod.hpp"
#include "Freya/Asset/SkinnedModel.hpp"
#include "Freya/Asset/SkinnedModelImport.hpp"
#include "Freya/Asset/Vertex.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// CPU vertex data for one submesh. Parallel to SkinnedModel::submeshes.
    struct PreparedSkinnedMesh
    {
        std::vector<Vertex>        vertices;
        std::vector<std::uint32_t> indices;
        std::uint32_t              materialIndex = 0;
        /// Built from an explicit chain; empty = use `lodOptions`.
        std::vector<std::vector<std::uint32_t>> lods {};
        std::vector<float>                      screenSizes {};
    };

    struct PreparedSkinnedModel::Impl
    {
        Assimp::Importer importer; // owns `scene`
        const aiScene*   scene = nullptr;
        std::string      path;
        std::string      error;
        bool             valid = false;

        MeshLodBuildOptions lodOptions { .enabled = false };

        /// Skeleton, clips and nodes; submesh handles are unset until commit.
        SkinnedModel model;
        /// Vertex data, parallel to `model.submeshes`.
        std::vector<PreparedSkinnedMesh> meshes;
    };

} // namespace FREYA_NAMESPACE
