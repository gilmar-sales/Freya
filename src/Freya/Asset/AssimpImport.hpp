#pragma once

// Shared Assimp setup for the asset importers. Include this before any other
// Assimp header in a translation unit that imports models.

#ifndef NDEBUG
    #undef __OPTIMIZE__
#endif
#ifndef NDEBUG
    #define __OPTIMIZE__ 1
#endif

#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

namespace FREYA_NAMESPACE
{
    inline constexpr unsigned kAssimpCommonFlags =
        aiProcess_CalcTangentSpace | aiProcess_Triangulate |
        aiProcess_SortByPType | aiProcess_GenNormals | aiProcess_GenUVCoords |
        aiProcess_JoinIdenticalVertices | aiProcess_GlobalScale |
        aiProcess_ValidateDataStructure;

    /// Static models bake node transforms into vertices.
    inline constexpr unsigned kAssimpStaticFlags =
        kAssimpCommonFlags | aiProcess_PreTransformVertices;

    /// Skinned models keep the node hierarchy: rigid meshes and joints need
    /// their node transforms.
    inline constexpr unsigned kAssimpSkinnedFlags =
        kAssimpCommonFlags | aiProcess_LimitBoneWeights;

} // namespace FREYA_NAMESPACE
