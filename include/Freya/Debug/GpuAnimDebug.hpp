#pragma once

#include "Freya/Asset/GpuAnimation.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Cumulative clip-cache counters since the pass was built.
     *
     * ResetClipCache keeps them: they describe the whole session.
     */
    struct GpuAnimCacheCounters
    {
        std::uint64_t hits             = 0; ///< EnsureClipResident hits
        std::uint64_t misses           = 0; ///< placements that uploaded
        std::uint64_t evictions        = 0; ///< residents evicted (LRU)
        std::uint64_t uploadedBytes    = 0; ///< clip headers + samples written
        std::uint32_t rejectedInvalid  = 0; ///< bad key/shape/source
        std::uint32_t rejectedTooLarge = 0; ///< clip > sample pool
        std::uint32_t rejectedNoHeader = 0; ///< every header pinned
        std::uint32_t rejectedBusy     = 0; ///< leased by frames
        std::uint32_t rejectedPinned   = 0; ///< samples held by pins
        std::uint32_t rejectedFragmented     = 0; ///< free total, no run
        std::uint32_t rejectedNoSpace        = 0; ///< direct write, no room
        std::uint32_t rejectedEvictionClosed = 0; ///< staging is open
        std::uint32_t batchRejected          = 0; ///< UploadBakes refused
    };

    /**
     * @brief Toolkit-agnostic view of #GpuAnimPass resident clip cache.
     */
    struct GpuAnimDebugSnapshot
    {
        struct ClipSlot
        {
            std::uint32_t slot       = 0;
            std::uint64_t key        = 0;
            bool          resident   = false;
            bool          pinned     = false;
            std::uint64_t lastTouch  = 0;
            std::uint32_t frames     = 0;
            std::uint32_t joints     = 0; ///< per-frame joint count
            std::uint32_t sampleBase = 0; ///< first sample in the pool
            std::uint32_t leases     = 0; ///< frames still referencing it
        };

        struct SkeletonSlot
        {
            std::uint32_t slot      = 0;
            std::uint64_t key       = 0;
            bool          resident  = false;
            bool          pinned    = false;
            std::uint64_t lastTouch = 0;
            std::uint32_t joints    = 0;
            std::uint32_t rootJoint = 0xffffffffu;
        };

        bool          enabled                 = false;
        bool          quantizedJoints         = false;
        bool          timestampQueriesEnabled = false;
        std::uint32_t instanceCount           = 0;
        std::uint32_t skeletonJoints          = 0; ///< slot 0 joint count
        std::uint32_t maxClips                = 0; ///< clip header capacity
        std::uint32_t maxSkeletons            = 0;
        std::uint32_t maxBakedJoints          = 0; ///< largest clip (samples)
        /// Legacy: sample pool / header count. Not a per-clip limit.
        std::uint32_t jointsPerClipSlot = 0;
        std::uint32_t residentClips     = 0;
        std::uint32_t residentSkeletons = 0;
        std::uint32_t extractRequests   = 0;

        /// Sample pool occupancy, in joint samples (not bytes).
        std::uint32_t sampleCapacity = 0;
        std::uint32_t sampleUsed     = 0;
        std::uint32_t sampleFree     = 0;
        std::uint32_t largestFreeRun = 0;
        std::uint32_t freeRuns       = 0;
        /// Clips referenced by instances staged or in flight.
        std::uint32_t leasedClips = 0;

        GpuAnimCacheCounters cache;

        std::vector<ClipSlot>     slots;
        std::vector<SkeletonSlot> skeletons;
    };

} // namespace FREYA_NAMESPACE
