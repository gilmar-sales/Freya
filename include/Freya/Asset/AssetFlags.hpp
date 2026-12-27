#pragma once

#include "Freya/Config.hpp"
#include "Freya/Core/Flags.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    enum class SceneInstanceFlags : std::uint32_t
    {
        None        = 0,
        CastShadows = 1u,
        Translucent = 2u,
        Skinned     = 4u,
        // Set by Freya, ignored in uploads.
        DoubleSided = 8u,  ///< drawn without back-face culling
        Static      = 16u, ///< in a static batch: no object motion
        Hidden      = 32u  ///< hidden batch or free slot: never drawn
    };

    /// The Freya-owned bits above: stripped from SceneInstanceUpload::flags.
    inline constexpr SceneInstanceFlags kSceneInstanceInternalFlags =
        SceneInstanceFlags::DoubleSided | SceneInstanceFlags::Static |
        SceneInstanceFlags::Hidden;

    enum class MaterialFlags : std::uint32_t
    {
        None          = 0,
        PackedMR      = 1u,
        Unlit         = 2u,
        DoubleSided   = 4u,
        ReceiveShadow = 8u,
        /// Set only for non-glTF packed ORM maps: with no separate occlusion
        /// texture, AO is read from the packed map's .r. glTF
        /// metallic-roughness maps leave .r unused, so glTF materials never set
        /// this flag.
        PackedOcclusion = 16u
    };

    enum class CullFlags : std::uint32_t
    {
        None       = 0,
        ReverseZ   = 1u,
        HizEnabled = 2u
    };

    static_assert(sizeof(SceneInstanceFlags) == 4);
    static_assert(sizeof(MaterialFlags) == 4);
    static_assert(sizeof(CullFlags) == 4);

} // namespace FREYA_NAMESPACE
