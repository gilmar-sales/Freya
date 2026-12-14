#pragma once

#include "Freya/Config.hpp"

#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief CPU-only residency policy for GpuAnimPass clip headers and joint
     * samples. Holds no Vulkan state.
     *
     * Each resident clip owns a stable header index (what instances reference)
     * and a contiguous run of `frameCount * jointCount` samples in the shared
     * sample pool. The header index never moves while the clip is resident;
     * the sample base may differ between loads.
     *
     * Commit rule: a request either fully succeeds or leaves the table as it
     * was. Victims are planned on a temporary copy of the free runs and are
     * only released when both a header index and a sample run are available.
     */
    class ClipResidencyTable
    {
      public:
        static constexpr std::uint32_t kNone = 0xffffffffu;

        enum class Outcome : std::uint8_t
        {
            Hit,            ///< key already resident (LRU touched)
            Placed,         ///< placed: caller uploads samples at sampleBase
            InvalidKey,     ///< key is zero
            InvalidShape,   ///< frameCount or jointCount is zero
            SourceMismatch, ///< source sample count != frameCount * jointCount
            Overflow,       ///< dimensions exceed 32-bit or 64-bit products
            ExceedsBudget,  ///< one clip is larger than the whole sample pool
            DuplicateKey,  ///< direct placement: key already resident elsewhere
            InvalidHeader, ///< direct placement: header index out of range
            NoHeaderSlot,  ///< every header is pinned, none can be evicted
            EvictionClosed, ///< would need eviction while it is closed
            Busy,           ///< blocked only by residents leased by frames
            Pinned,         ///< sample space blocked by pinned residents
            Fragmented,     ///< enough free samples, no contiguous run
            NoSpace,        ///< direct placement: not enough free samples
        };

        struct Request
        {
            std::uint64_t key               = 0;
            std::uint64_t frameCount        = 0;
            std::uint64_t jointCount        = 0;
            std::uint64_t sourceSampleCount = 0; ///< size of the source data
        };

        struct Placement
        {
            Outcome       outcome     = Outcome::InvalidKey;
            std::uint32_t header      = kNone;
            std::uint32_t sampleBase  = 0;
            std::uint32_t sampleCount = 0;

            [[nodiscard]] bool IsOk() const
            {
                return outcome == Outcome::Hit || outcome == Outcome::Placed;
            }
        };

        struct Entry
        {
            std::uint64_t key         = 0;
            std::uint32_t sampleBase  = 0;
            std::uint32_t sampleCount = 0;
            std::uint32_t frameCount  = 0;
            std::uint32_t jointCount  = 0;
            std::uint64_t lastTouch   = 0;
            std::uint32_t leases      = 0;
            bool          resident    = false;
            bool          pinned      = false;
            std::uint32_t lruPrev     = kNone;
            std::uint32_t lruNext     = kNone;
        };

        ClipResidencyTable(std::uint32_t headerCount,
                           std::uint32_t sampleCapacity);

        /**
         * @brief Hit or place. A miss may evict unpinned, unleased residents
         * (least recently used first) when @p allowEviction is true.
         * @param evicted Optional; receives the headers evicted on success.
         */
        Placement Ensure(const Request&              request,
                         bool                        allowEviction,
                         std::vector<std::uint32_t>* evicted = nullptr);

        /**
         * @brief Direct write into a chosen header. Never evicts other clips.
         * Replacing a resident header frees its old samples first; on failure
         * the old resident is kept.
         */
        Placement Place(std::uint32_t header, const Request& request);

        /// @return header index, or kNone on miss. Does not touch LRU.
        [[nodiscard]] std::uint32_t Find(std::uint64_t key) const;

        /// @return true if the header is resident (LRU / clock refreshed).
        bool Touch(std::uint32_t header);

        /// @return false if the header is not resident.
        bool SetPinned(std::uint32_t header, bool pinned);

        /// Frees a resident header. Refused (false) while it is leased.
        bool Remove(std::uint32_t header);

        /// Frame lease: a leased resident cannot be evicted, removed or
        /// overwritten. Only valid on a resident header.
        bool Lease(std::uint32_t header);
        bool Unlease(std::uint32_t header);

        /// Drops every resident, lease and free-run fragment.
        void Clear();

        [[nodiscard]] const Entry& Get(std::uint32_t header) const;

        [[nodiscard]] std::uint32_t HeaderCount() const;
        [[nodiscard]] std::uint32_t SampleCapacity() const
        {
            return mSampleCapacity;
        }
        [[nodiscard]] std::uint32_t ResidentCount() const { return mResident; }
        [[nodiscard]] std::uint64_t UsedSamples() const { return mUsedSamples; }
        [[nodiscard]] std::uint64_t FreeSamples() const
        {
            return mSampleCapacity - mUsedSamples;
        }
        [[nodiscard]] std::uint32_t LargestFreeRun() const;
        [[nodiscard]] std::uint32_t FreeRunCount() const
        {
            return static_cast<std::uint32_t>(mFreeRuns.size());
        }

        /// Validates internal invariants (tests and debug). O(n log n).
        [[nodiscard]] bool CheckInvariants() const;

      public:
        /// Outcome::Placed when the request is well formed; sets @p count.
        /// Pure: needs no table state. @p capacity is the sample pool size.
        static Outcome ValidateShape(const Request& request,
                                     std::uint32_t  capacity,
                                     std::uint32_t& count);

      private:
        using Runs = std::map<std::uint32_t, std::uint32_t>; ///< start -> len

        static void          ReleaseRun(Runs& runs, std::uint32_t start,
                                        std::uint32_t len);
        static std::uint32_t FindFirstFit(const Runs& runs, std::uint32_t need,
                                          bool& found);
        static void          CarveRun(Runs& runs, std::uint32_t start,
                                      std::uint32_t need);

        /// Simulates releasing LRU victims until @p need fits and a header is
        /// free. Works on a copy; never changes the table.
        bool PlanVictims(std::uint32_t need, bool allowEviction,
                         bool                        includeLeased,
                         std::vector<std::uint32_t>& victims) const;

        /// Reason for a request that PlanVictims could not satisfy.
        [[nodiscard]] Outcome ClassifyBlocked(std::uint32_t need) const;

        void LruUnlink(std::uint32_t header);
        void LruPushTail(std::uint32_t header);

        /// Frees a resident without touching the free-header stack order.
        void FreeResident(std::uint32_t header);
        void TakeHeader(std::uint32_t header);
        void ActivateEntry(std::uint32_t header, const Request& request,
                           std::uint32_t sampleBase, bool keepPin);

        std::uint32_t                                    mSampleCapacity = 0;
        std::vector<Entry>                               mEntries;
        std::vector<std::uint32_t>                       mFreeHeaders;
        std::unordered_map<std::uint64_t, std::uint32_t> mKeyIndex;
        Runs                                             mFreeRuns;
        std::uint32_t                                    mLruHead     = kNone;
        std::uint32_t                                    mLruTail     = kNone;
        std::uint64_t                                    mClock       = 1;
        std::uint32_t                                    mResident    = 0;
        std::uint64_t                                    mUsedSamples = 0;
    };

} // namespace FREYA_NAMESPACE
