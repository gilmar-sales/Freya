#pragma once

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Config.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <cstdint>
#include <optional>
#include <string>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Surface coverage mode for materials.
     *
     * Opaque/Mask stay in the deferred MDI stream. Blend is culled into the
     * separate WBOIT translucent MDI pass (order-independent).
     */
    enum class AlphaMode : std::uint32_t
    {
        Opaque = 0,
        Mask   = 1,
        Blend  = 2,
    };

    /**
     * @brief Hot draw metadata (technique + coverage) for scene upload.
     *
     * Avoids copying the full material on the instance upload path.
     */
    struct MaterialDrawInfo
    {
        std::uint32_t techniqueId = 0;
        AlphaMode     alphaMode   = AlphaMode::Opaque;
    };

} // namespace FREYA_NAMESPACE
