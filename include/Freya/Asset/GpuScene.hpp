#pragma once

#include "Freya/Asset/AssetFlags.hpp"
#include "Freya/Config.hpp"
#include "Freya/Core/Limits.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    constexpr std::uint32_t kMaxBindlessTextures = 1024;
    constexpr std::uint32_t kMaxMeshInfos        = 4096;
    constexpr std::uint32_t kMaxLodsPerMesh      = 4;

    constexpr std::uint32_t kTechniqueFilterAll    = 0xFFFFFFFFu;
    constexpr std::uint32_t kMaxMaterialTechniques = 8;

    /// G-buffer technique of terrain materials, built into Freya.
    constexpr std::uint32_t kTerrainTechnique = kMaxMaterialTechniques - 1;

    /// Terrains alive at once, and the size of the table that describes them
    /// (8 blocks of 448 bytes; see Shaders/Material/terrain.frag).
    constexpr std::uint32_t kMaxTerrains        = 8;
    constexpr std::size_t   kTerrainHeaderBytes = kMaxTerrains * 448;

    constexpr std::uint32_t kBindlessWhiteTexture = 0;
    constexpr std::uint32_t kBindlessBlackTexture = 1;

    enum class CullMode : std::uint32_t
    {
        Camera      = 0,
        Shadow      = 1,
        Translucent = 2,
    };

    /**
     * @brief How a draw-list execution treats back faces.
     *
     * Every draw list is split into a single-sided and a double-sided range
     * (instances are ordered so double-sided ones come last).
     */
    enum class DrawCulling : std::uint32_t
    {
        /// Draw both ranges under whatever cull state the bound pipeline has.
        AsBound = 0,
        /// Cull back faces of single-sided ranges, none for double-sided.
        /// Requires a pipeline with dynamic cull mode (see
        /// DeferredCompressedPass).
        BackfaceByMaterial = 1,
    };

    /**
     * @brief Per-LOD draw range (std430). Shared vertices via vertexOffset.
     */
    struct MeshLodInfo
    {
        std::uint32_t indexCount   = 0;
        std::uint32_t firstIndex   = 0;
        std::int32_t  vertexOffset = 0;
        /// Screen diameter (px) below which this LOD is used. 0 = from
        /// WindowOptions::meshLodPixelRef / meshLodStep.
        float screenSize = 0.0f;
    };

    static_assert(sizeof(MeshLodInfo) == 16, "MeshLodInfo must match GLSL");

    /**
     * @brief GPU mesh table entry (std430). Indexed by meshId.
     *
     * LOD ranges live in a side table at [lodBase, lodBase+lodCount).
     */
    struct MeshInfo
    {
        std::uint32_t lodCount      = 0;
        std::uint32_t lodBase       = 0;
        std::uint32_t impostor      = 0; ///< 1-based impostor table index
        std::uint32_t impostorOwner = 0; ///< this mesh emits the quad
        std::uint32_t _pad2         = 0;
        std::uint32_t _pad3         = 0;
        std::uint32_t _pad4         = 0;
        std::uint32_t _pad5         = 0;
        Vec4          aabbMin       = Vec4(0.0f); ///< xyz = min
        Vec4          aabbMax       = Vec4(0.0f); ///< xyz = max
    };

    static_assert(sizeof(MeshInfo) == 64, "MeshInfo must match GLSL std430");
    static_assert(offsetof(MeshInfo, aabbMin) == 32,
                  "MeshInfo::aabbMin std430 offset");
    static_assert(offsetof(MeshInfo, aabbMax) == 48,
                  "MeshInfo::aabbMax std430 offset");

    /**
     * @brief Per-instance scene record for cull compute (std430).
     */
    struct SceneInstance
    {
        Mat4               model       = Mat4(1.0f);
        std::uint32_t      meshId      = 0;
        std::uint32_t      materialId  = 0;
        std::uint32_t      entityId    = 0;
        SceneInstanceFlags flags       = SceneInstanceFlags::CastShadows;
        std::uint32_t      techniqueId = 0;
        /// Rigid = `kNoSkin`; skinned = palette offset (was _pad0).
        std::uint32_t boneOffset = kNoSkin;
        std::uint32_t _pad1      = 0;
        std::uint32_t _pad2      = 0;
    };

    static_assert(sizeof(SceneInstance) == 96,
                  "SceneInstance must match GLSL std430");

    /// Free vec4 values per material, read only by custom techniques.
    constexpr std::uint32_t kMaterialCustomParams = 8;

    /// vec4 values shared by every material, read only by custom techniques.
    constexpr std::uint32_t kMaterialGlobalParams = 32;

    /**
     * @brief Bindless material table entry (std430).
     */
    struct MaterialGPU
    {
        std::uint32_t albedoIndex        = kBindlessWhiteTexture;
        std::uint32_t normalIndex        = kBindlessWhiteTexture;
        std::uint32_t roughnessIndex     = kBindlessWhiteTexture;
        std::uint32_t emissiveIndex      = kBindlessBlackTexture;
        std::uint32_t metalnessIndex     = kBindlessBlackTexture;
        std::uint32_t alphaMode          = 0; ///< AlphaMode as uint
        float         clearcoat          = 0.f;
        float         clearcoatRoughness = 0.03f;
        Vec4          albedoFactor       = Vec4(1.0f);
        Vec4          emissiveFactor     = Vec4(1.0f); ///< w = ao
        Vec2          roughMetal         = Vec2(1.0f);
        float materialId  = 0.0f; ///< CPU id; G-buffer albedo.a is 8-bit id
        float alphaCutoff = 0.0f;
        std::uint32_t occlusionIndex =
            kBindlessWhiteTexture; ///< AO (.r) or packed ORM .r
        MaterialFlags flags = MaterialFlags::ReceiveShadow; ///< MaterialFlags
        float         transmission = 0.f;  ///< 0–1; OIT refraction when >0
        float         ior          = 1.5f; ///< index of refraction
        /// Meaning is defined by the technique. Zero unless set.
        Vec4 custom[kMaterialCustomParams] {};
        /// rgb: color of white light after attenuationDistance metres inside
        /// the volume; w: that distance, 0 to tint at the surface instead.
        Vec4 attenuation = Vec4(1.0f, 1.0f, 1.0f, 0.0f);
        /// x: dielectric reflectance at normal incidence; y: volume thickness
        /// in mesh units, 0 for a thin wall; z: bindless index of the
        /// transmission map; w: packed bottom fade, 0 off.
        Vec4 optics = Vec4(0.04f, 0.0f, 0.0f, 0.0f);
    };

    static_assert(sizeof(MaterialGPU) == 256, "MaterialGPU must match GLSL");

    /**
     * @brief Cull push constants (Approach B: per-instance compact + LOD).
     */
    struct CullPushConstants
    {
        Mat4          viewProj { 1.0f };
        Vec4          cameraPos     = Vec4(0.0f); ///< xyz
        Vec2          screenSize    = Vec2(1.0f);
        std::uint32_t instanceCount = 0;
        std::uint32_t cullMode      = 0;
        CullFlags     reverseZ      = CullFlags::None;
        CullFlags     hizEnabled    = CullFlags::None;
        float         lodPixelRef   = 128.0f; ///< ~pixels of diameter for LOD0
        float         lodStep       = 1.75f;  ///< diameter shrink per LOD
        /// `kTechniqueFilterAll` or a concrete technique id.
        std::uint32_t techniqueFilter = kTechniqueFilterAll;
        /// Number of single-sided instances (a per-instance flag, not their
        /// position). Splits each draw list in two ranges: survivors that are
        /// single-sided go to [0, singleSidedCount), the rest to
        /// [singleSidedCount, capacity). See DrawCulling.
        std::uint32_t singleSidedCount = 0;
        std::uint32_t maxDraws         = 0;
        float         hizDepthBias     = 1e-4f;
    };

    static_assert(sizeof(CullPushConstants) == 128, "CullPushConstants size");

} // namespace FREYA_NAMESPACE
