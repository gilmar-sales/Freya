#pragma once

#include "Freya/Config.hpp"

#include <cstdint>
#include <expected>
#include <string>

namespace FREYA_NAMESPACE
{
    /// Upper bound for WindowOptions::gpuAnimClipCapacity.
    constexpr std::uint32_t kGpuAnimMaxClipCapacity = 4096;
    /// Upper bound for WindowOptions::gpuAnimSkeletonCapacity.
    constexpr std::uint32_t kGpuAnimMaxSkeletonCapacity = 4096;

    /**
     * @brief Effective GPU anim clip cache dimensions, resolved from options.
     */
    struct GpuAnimCacheLayout
    {
        std::uint32_t clipCapacity   = 0; ///< clip header slots
        std::uint32_t sampleCapacity = 0; ///< joint samples in the pool
        std::uint32_t sampleStride   = 0; ///< bytes per sample
        std::uint64_t sampleBytes    = 0; ///< sampleCapacity * sampleStride
        std::uint64_t headerBytes    = 0; ///< (clipCapacity + 1) headers
    };

    /**
     * @brief Resolves the cache layout, or a diagnostic for invalid input.
     *
     * Runs before any GPU allocation. @p maxStorageRange is the device's
     * maxStorageBufferRange; both SSBOs must fit in one descriptor range.
     * The header buffer holds one extra zeroed entry (index clipCapacity)
     * that instances use for inactive or unresolved channels.
     */
    [[nodiscard]] std::expected<GpuAnimCacheLayout, std::string>
    ResolveGpuAnimCacheLayout(
        std::uint32_t clipCapacity, std::uint64_t bakeBytes,
        std::uint32_t sampleStride, std::uint32_t headerStride,
        std::uint64_t maxStorageRange);

    /**
     * @brief Validates the skeleton atlas capacity, or returns a diagnostic.
     *
     * @p bytesPerSlot is the largest per-skeleton slab among the atlas
     * buffers; that buffer must fit in @p maxStorageRange.
     */
    [[nodiscard]] std::expected<std::uint32_t, std::string>
    ResolveGpuAnimSkeletonCapacity(std::uint32_t skeletonCapacity,
                                   std::uint64_t bytesPerSlot,
                                   std::uint64_t maxStorageRange);

} // namespace FREYA_NAMESPACE
