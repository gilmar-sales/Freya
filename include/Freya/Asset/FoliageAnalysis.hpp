#pragma once

#include "Freya/Asset/Vertex.hpp"
#include "Freya/Export.hpp"

#include <cstdint>
#include <span>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Foliage wind data of a rigid mesh, kept in Vertex::weights, which
     * rigid meshes do not otherwise read. Skin weights are never negative, so
     * w < 0 marks analysed data.
     *
     *  - x: unchanged
     *  - y: leaf motion weight 0..1 (leaf cards and grass blades)
     *  - z: phase 0..1, one per card
     *  - w: kFoliageAnalysed, or kFoliageStatic for a model without leaves
     */
    inline constexpr float kFoliageAnalysed = -1.0f;
    inline constexpr float kFoliageStatic   = -2.0f;

    struct FoliageStats
    {
        std::uint32_t cards  = 0; ///< raised planar pieces (leaf cards)
        std::uint32_t blades = 0; ///< open pieces rooted on the ground
        std::uint32_t solid  = 0; ///< trunks, branches, closed shapes

        [[nodiscard]] bool HasLeaves() const { return cards + blades > 0; }
    };

    /// Finds leaf cards and blades by connected component, from geometry only,
    /// and writes weights y/z/w of every vertex (w = kFoliageAnalysed).
    FRA_API FoliageStats AnalyzeFoliage(std::span<Vertex>              vertices,
                                        std::span<const std::uint32_t> indices);

    /// Marks vertices of a model in which no mesh has leaves: it never sways.
    FRA_API void MarkFoliageStatic(std::span<Vertex> vertices);
} // namespace FREYA_NAMESPACE
