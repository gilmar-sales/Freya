#pragma once

#include "Freya/Core/Gpu/ClipResidencyTable.hpp"
#include "Freya/Core/Gpu/GpuAnimCacheLayout.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Debug/GpuAnimDebug.hpp"

#include <Skirnir/Skirnir.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// Settings that fix the size and format of a cache. Renderers whose
    /// options resolve to the same config share one GpuAnimCache.
    struct GpuAnimCacheConfig
    {
        bool          quantized        = true;
        std::uint32_t clipCapacity     = 0;
        std::uint32_t sampleCapacity   = 0;
        std::uint32_t skeletonCapacity = 0;

        bool operator==(const GpuAnimCacheConfig&) const = default;
    };

    /**
     * @brief Clip and skeleton residency plus the buffers behind it, owned by
     * the device and shared by every GpuAnimPass with the same config.
     *
     * Per-window state (instances, frame leases, readback, timing) stays in
     * GpuAnimPass. Frame leases are counted in @ref clips, so one window's
     * staged or in-flight instances protect a clip from every other window.
     */
    struct GpuAnimCache
    {
        struct SkeletonSlot
        {
            std::uint64_t key       = 0;
            bool          resident  = false;
            bool          pinned    = false;
            std::uint64_t lastTouch = 0;
            std::uint32_t joints    = 0;
            std::uint32_t rootJoint = 0xffffffffu;
        };

        GpuAnimCache(const GpuAnimCacheConfig& config,
                     const GpuAnimCacheLayout& layout) :
            config(config), layout(layout),
            clips(layout.clipCapacity, layout.sampleCapacity),
            skeletons(config.skeletonCapacity)
        {
        }

        const GpuAnimCacheConfig config;
        const GpuAnimCacheLayout layout;

        skr::Arc<Buffer> parentsBuffer;
        skr::Arc<Buffer> invBindBuffer;
        skr::Arc<Buffer> skeletonHeaderBuffer;
        skr::Arc<Buffer> clipHeaderBuffer;
        skr::Arc<Buffer> jointsBuffer;
        skr::Arc<Buffer> boneMaskBuffer;
        skr::Arc<Buffer> restJointsBuffer;
        // Compute intermediates, written and read inside one dispatch. Every
        // dispatch starts with a compute barrier, so windows can share them.
        skr::Arc<Buffer> localScratchBuffer;
        skr::Arc<Buffer> globalScratchBuffer;

        // Guarded by clipLock.
        ClipResidencyTable   clips;
        GpuAnimCacheCounters counters;
        /// Advances on every full reset; lease lists from before it are void.
        std::uint64_t clipGeneration = 0;
        SpinLock      clipLock;

        // Guarded by skeletonLock.
        std::vector<SkeletonSlot> skeletons;
        std::uint64_t             skeletonTouchClock = 1;
        std::uint32_t             slot0Joints        = 0;
        SpinLock                  skeletonLock;

        /// Windows with instance staging open. Eviction is closed while any.
        std::atomic<std::uint32_t> openStaging { 0 };
    };

    /**
     * @brief Device-lifetime lookup of live caches. Holds weak references: a
     * cache is destroyed with the last renderer that uses it.
     */
    class GpuAnimCacheRegistry
    {
      public:
        /// Returns the live cache for @p config, or the one @p create builds.
        template <typename Create>
        skr::Arc<GpuAnimCache> Acquire(const GpuAnimCacheConfig& config,
                                       Create&&                  create)
        {
            const std::lock_guard lock { mMutex };
            std::erase_if(mCaches, [](const auto& entry) {
                return entry.cache.expired();
            });
            for (const auto& entry : mCaches)
                if (entry.config == config)
                    if (auto cache = entry.cache.lock())
                        return cache;

            skr::Arc<GpuAnimCache> cache = create();
            mCaches.push_back({ config, cache });
            return cache;
        }

      private:
        struct Entry
        {
            GpuAnimCacheConfig         config;
            skr::WeakArc<GpuAnimCache> cache;
        };

        std::mutex         mMutex;
        std::vector<Entry> mCaches;
    };
} // namespace FREYA_NAMESPACE
