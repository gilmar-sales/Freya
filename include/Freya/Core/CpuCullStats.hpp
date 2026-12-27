#pragma once

/**
 * @file CpuCullStats.hpp
 * @brief Counters of the coarse CPU culling of static batches.
 */

#include "Freya/Config.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Static batch culling done on the CPU, for the last camera view.
     * All zero while there are no static batches or CPU culling is off.
     */
    struct CpuCullStats
    {
        std::uint32_t staticInstances  = 0; ///< not hidden
        std::uint32_t visibleInstances = 0; ///< sent to the GPU cull
        std::uint32_t blocks           = 0;
        std::uint32_t visibleBlocks    = 0;
        float         cullMs  = 0.0f; ///< last block test and ID upload
        float         buildMs = 0.0f; ///< last rebuild (batches changed)
    };

} // namespace FREYA_NAMESPACE
