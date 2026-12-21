#pragma once

#include "Freya/Asset/AssetFlags.hpp"
#include "Freya/Config.hpp"
#include "Freya/Core/Limits.hpp"

#include <cstdint>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Per-instance vertex attributes (binding 1).
     *
     * model/prevModel drive rigid pose + motion vectors. For skinned meshes the
     * VS also uses boneOffset into the bone matrix SSBO (prevBones for motion
     * vectors). materialId/entityId are consumed by GBuffer/Pick without
     * per-draw binds.
     */
    struct InstanceTransform
    {
        Mat4               model      = Mat4(1.0f);
        Mat4               prevModel  = Mat4(1.0f);
        std::uint32_t      materialId = 0;
        std::uint32_t      entityId   = 0;
        SceneInstanceFlags flags      = SceneInstanceFlags::None;
        std::uint32_t      boneOffset = kNoSkin;
    };

} // namespace FREYA_NAMESPACE
