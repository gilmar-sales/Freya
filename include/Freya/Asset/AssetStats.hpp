#pragma once

#include "Freya/Config.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    /// Live-object counts and GPU footprint of one asset pool.
    struct PoolStats
    {
        std::uint32_t live     = 0; ///< Slots holding a live object
        std::uint32_t capacity = 0; ///< Slot limit; 0 means unbounded
        /// Device memory referenced by live objects. Zero for pools whose
        /// data lives in a shared table (materials).
        std::uint64_t gpuBytes = 0;
    };

    /// Device-local heap usage as reported by the allocator.
    struct GpuMemoryBudget
    {
        std::uint64_t usedBytes   = 0;
        std::uint64_t budgetBytes = 0;
        /// True when VK_EXT_memory_budget is not enabled, so the budget is
        /// the driver's estimate rather than a reported value.
        bool estimated = false;

        /// usedBytes / budgetBytes, or 0 when the budget is unknown.
        [[nodiscard]] double Ratio() const
        {
            return budgetBytes == 0 ? 0.0
                                    : static_cast<double>(usedBytes) /
                                          static_cast<double>(budgetBytes);
        }
    };
} // namespace FREYA_NAMESPACE
