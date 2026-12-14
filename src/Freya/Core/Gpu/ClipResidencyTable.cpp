#include "Freya/Core/Gpu/ClipResidencyTable.hpp"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <limits>
#include <utility>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::uint64_t kU32Max =
            std::numeric_limits<std::uint32_t>::max();
    }

    ClipResidencyTable::ClipResidencyTable(const std::uint32_t headerCount,
                                           const std::uint32_t sampleCapacity) :
        mSampleCapacity(sampleCapacity)
    {
        mEntries.resize(headerCount);
        Clear();
    }

    void ClipResidencyTable::Clear()
    {
        for (auto& e : mEntries)
            e = Entry {};
        mFreeHeaders.clear();
        mFreeHeaders.reserve(mEntries.size());
        // Pop order yields the lowest header first.
        for (auto i = mEntries.size(); i-- > 0;)
            mFreeHeaders.push_back(static_cast<std::uint32_t>(i));
        mKeyIndex.clear();
        mFreeRuns.clear();
        if (mSampleCapacity > 0)
            mFreeRuns.emplace(0u, mSampleCapacity);
        mLruHead     = kNone;
        mLruTail     = kNone;
        mResident    = 0;
        mUsedSamples = 0;
    }

    std::uint32_t ClipResidencyTable::HeaderCount() const
    {
        return static_cast<std::uint32_t>(mEntries.size());
    }

    const ClipResidencyTable::Entry& ClipResidencyTable::Get(
        const std::uint32_t header) const
    {
        assert(header < mEntries.size());
        return mEntries[header];
    }

    std::uint32_t ClipResidencyTable::LargestFreeRun() const
    {
        std::uint32_t best = 0;
        for (const auto& [start, len] : mFreeRuns)
            best = std::max(best, len);
        return best;
    }

    ClipResidencyTable::Outcome ClipResidencyTable::ValidateShape(
        const Request& r, const std::uint32_t capacity, std::uint32_t& count)
    {
        count = 0;
        if (r.key == 0)
            return Outcome::InvalidKey;
        if (r.frameCount == 0 || r.jointCount == 0)
            return Outcome::InvalidShape;
        if (r.frameCount > kU32Max || r.jointCount > kU32Max)
            return Outcome::Overflow;
        if (r.frameCount >
            std::numeric_limits<std::uint64_t>::max() / r.jointCount)
            return Outcome::Overflow;
        const auto product = r.frameCount * r.jointCount;
        if (product > capacity)
            return Outcome::ExceedsBudget;
        if (r.sourceSampleCount != product)
            return Outcome::SourceMismatch;
        count = static_cast<std::uint32_t>(product);
        return Outcome::Placed;
    }

    void ClipResidencyTable::ReleaseRun(Runs& runs, std::uint32_t start,
                                        std::uint32_t len)
    {
        auto next = runs.lower_bound(start);
        if (next != runs.begin())
        {
            auto prev = std::prev(next);
            if (static_cast<std::uint64_t>(prev->first) + prev->second == start)
            {
                len   = len + prev->second;
                start = prev->first;
                runs.erase(prev);
            }
        }
        if (next != runs.end() &&
            static_cast<std::uint64_t>(start) + len == next->first)
        {
            len += next->second;
            runs.erase(next);
        }
        runs.emplace(start, len);
    }

    std::uint32_t ClipResidencyTable::FindFirstFit(
        const Runs& runs, std::uint32_t need, bool& found)
    {
        for (const auto& [start, len] : runs)
        {
            if (len >= need)
            {
                found = true;
                return start;
            }
        }
        found = false;
        return 0;
    }

    void ClipResidencyTable::CarveRun(Runs& runs, std::uint32_t start,
                                      std::uint32_t need)
    {
        const auto it = runs.find(start);
        assert(it != runs.end() && it->second >= need);
        const auto len = it->second;
        runs.erase(it);
        if (len > need)
            runs.emplace(start + need, len - need);
    }

    void ClipResidencyTable::LruUnlink(const std::uint32_t header)
    {
        auto&      e    = mEntries[header];
        const auto prev = e.lruPrev;
        const auto next = e.lruNext;
        if (prev != kNone)
            mEntries[prev].lruNext = next;
        else
            mLruHead = next;
        if (next != kNone)
            mEntries[next].lruPrev = prev;
        else
            mLruTail = prev;
        e.lruPrev = kNone;
        e.lruNext = kNone;
    }

    void ClipResidencyTable::LruPushTail(const std::uint32_t header)
    {
        auto& e   = mEntries[header];
        e.lruPrev = mLruTail;
        e.lruNext = kNone;
        if (mLruTail != kNone)
            mEntries[mLruTail].lruNext = header;
        else
            mLruHead = header;
        mLruTail = header;
    }

    void ClipResidencyTable::FreeResident(const std::uint32_t header)
    {
        auto& e = mEntries[header];
        assert(e.resident);
        if (!e.pinned)
            LruUnlink(header);
        ReleaseRun(mFreeRuns, e.sampleBase, e.sampleCount);
        mKeyIndex.erase(e.key);
        mUsedSamples -= e.sampleCount;
        --mResident;
        e = Entry {};
        mFreeHeaders.push_back(header);
    }

    void ClipResidencyTable::TakeHeader(const std::uint32_t header)
    {
        const auto it =
            std::find(mFreeHeaders.begin(), mFreeHeaders.end(), header);
        assert(it != mFreeHeaders.end());
        mFreeHeaders.erase(it);
    }

    void ClipResidencyTable::ActivateEntry(const std::uint32_t header,
                                           const Request&      request,
                                           const std::uint32_t sampleBase,
                                           const bool          keepPin)
    {
        auto& e      = mEntries[header];
        e.key        = request.key;
        e.sampleBase = sampleBase;
        e.sampleCount =
            static_cast<std::uint32_t>(request.frameCount * request.jointCount);
        e.frameCount           = static_cast<std::uint32_t>(request.frameCount);
        e.jointCount           = static_cast<std::uint32_t>(request.jointCount);
        e.resident             = true;
        e.pinned               = keepPin;
        e.lastTouch            = ++mClock;
        mKeyIndex[request.key] = header;
        ++mResident;
        mUsedSamples += e.sampleCount;
        if (!keepPin)
            LruPushTail(header);
    }

    bool ClipResidencyTable::PlanVictims(
        const std::uint32_t         need,
        const bool                  allowEviction,
        const bool                  includeLeased,
        std::vector<std::uint32_t>& victims) const
    {
        victims.clear();
        Runs        runs        = mFreeRuns;
        std::size_t freeHeaders = mFreeHeaders.size();
        const auto  fits        = [&]() {
            if (freeHeaders == 0)
                return false;
            bool found = false;
            FindFirstFit(runs, need, found);
            return found;
        };

        if (fits())
            return true;
        if (!allowEviction)
            return false;

        for (auto h = mLruHead; h != kNone; h = mEntries[h].lruNext)
        {
            if (fits())
                break;
            const auto& e = mEntries[h];
            if (e.leases > 0 && !includeLeased)
                continue;
            victims.push_back(h);
            ReleaseRun(runs, e.sampleBase, e.sampleCount);
            ++freeHeaders;
        }
        return fits();
    }

    ClipResidencyTable::Outcome ClipResidencyTable::ClassifyBlocked(
        const std::uint32_t need) const
    {
        std::vector<std::uint32_t> scratch;
        if (PlanVictims(need, true, false, scratch))
            return Outcome::EvictionClosed;
        if (PlanVictims(need, true, true, scratch))
            return Outcome::Busy;

        // Nothing unpinned can be released, even ignoring leases.
        std::uint64_t evictable = 0;
        std::size_t   unpinned  = 0;
        for (auto h = mLruHead; h != kNone; h = mEntries[h].lruNext)
        {
            evictable += mEntries[h].sampleCount;
            ++unpinned;
        }
        if (mFreeHeaders.empty() && unpinned == 0)
            return Outcome::NoHeaderSlot;
        if (FreeSamples() + evictable < need)
            return Outcome::Pinned;
        return Outcome::Fragmented;
    }

    ClipResidencyTable::Placement ClipResidencyTable::Ensure(
        const Request& request, const bool allowEviction,
        std::vector<std::uint32_t>* evicted)
    {
        std::uint32_t count = 0;
        if (const auto v = ValidateShape(request, mSampleCapacity, count);
            v != Outcome::Placed)
            return Placement { .outcome = v };

        if (const auto hit = Find(request.key); hit != kNone)
        {
            Touch(hit);
            const auto& e = mEntries[hit];
            return Placement { .outcome     = Outcome::Hit,
                               .header      = hit,
                               .sampleBase  = e.sampleBase,
                               .sampleCount = e.sampleCount };
        }

        std::vector<std::uint32_t> victims;
        if (!PlanVictims(count, allowEviction, false, victims))
            return Placement { .outcome = ClassifyBlocked(count) };

        for (const auto h : victims)
        {
            if (evicted)
                evicted->push_back(h);
            FreeResident(h);
        }

        bool       found = false;
        const auto start = FindFirstFit(mFreeRuns, count, found);
        assert(found && !mFreeHeaders.empty());
        CarveRun(mFreeRuns, start, count);
        const auto header = mFreeHeaders.back();
        mFreeHeaders.pop_back();
        ActivateEntry(header, request, start, false);
        return Placement { .outcome     = Outcome::Placed,
                           .header      = header,
                           .sampleBase  = start,
                           .sampleCount = count };
    }

    ClipResidencyTable::Placement ClipResidencyTable::Place(
        const std::uint32_t header, const Request& request)
    {
        std::uint32_t count = 0;
        if (const auto v = ValidateShape(request, mSampleCapacity, count);
            v != Outcome::Placed)
            return Placement { .outcome = v, .header = header };
        if (header >= mEntries.size())
            return Placement { .outcome = Outcome::InvalidHeader,
                               .header  = header };

        const auto& old = mEntries[header];
        if (old.resident && old.leases > 0)
            return Placement { .outcome = Outcome::Busy, .header = header };
        if (const auto other = Find(request.key);
            other != kNone && other != header)
            return Placement { .outcome = Outcome::DuplicateKey,
                               .header  = header };

        const bool sameKey = old.resident && old.key == request.key;
        const bool keepPin = sameKey && old.pinned;

        Runs runs = mFreeRuns;
        if (old.resident)
            ReleaseRun(runs, old.sampleBase, old.sampleCount);
        bool       found = false;
        const auto start = FindFirstFit(runs, count, found);
        if (!found)
        {
            const std::uint64_t freeAfter =
                FreeSamples() + (old.resident ? old.sampleCount : 0u);
            return Placement {
                .outcome =
                    freeAfter >= count ? Outcome::Fragmented : Outcome::NoSpace,
                .header = header
            };
        }

        // FreeResident returns the header to the free stack; it is taken
        // straight back, so both branches end with the header in use.
        if (old.resident)
            FreeResident(header);
        TakeHeader(header);

        bool       refound = false;
        const auto base    = FindFirstFit(mFreeRuns, count, refound);
        assert(refound && base == start);
        CarveRun(mFreeRuns, base, count);
        ActivateEntry(header, request, base, keepPin);
        return Placement { .outcome     = Outcome::Placed,
                           .header      = header,
                           .sampleBase  = base,
                           .sampleCount = count };
    }

    std::uint32_t ClipResidencyTable::Find(const std::uint64_t key) const
    {
        if (key == 0)
            return kNone;
        const auto it = mKeyIndex.find(key);
        return it == mKeyIndex.end() ? kNone : it->second;
    }

    bool ClipResidencyTable::Touch(const std::uint32_t header)
    {
        if (header >= mEntries.size() || !mEntries[header].resident)
            return false;
        auto& e     = mEntries[header];
        e.lastTouch = ++mClock;
        if (!e.pinned && mLruTail != header)
        {
            LruUnlink(header);
            LruPushTail(header);
        }
        return true;
    }

    bool ClipResidencyTable::SetPinned(const std::uint32_t header,
                                       const bool          pinned)
    {
        if (header >= mEntries.size() || !mEntries[header].resident)
            return false;
        auto& e = mEntries[header];
        if (e.pinned == pinned)
            return true;
        if (pinned)
        {
            LruUnlink(header);
            e.pinned = true;
        }
        else
        {
            e.pinned = false;
            LruPushTail(header);
        }
        return true;
    }

    bool ClipResidencyTable::Remove(const std::uint32_t header)
    {
        if (header >= mEntries.size() || !mEntries[header].resident ||
            mEntries[header].leases > 0)
            return false;
        FreeResident(header);
        return true;
    }

    bool ClipResidencyTable::Lease(const std::uint32_t header)
    {
        if (header >= mEntries.size() || !mEntries[header].resident)
            return false;
        ++mEntries[header].leases;
        return true;
    }

    bool ClipResidencyTable::Unlease(const std::uint32_t header)
    {
        if (header >= mEntries.size() || mEntries[header].leases == 0)
            return false;
        --mEntries[header].leases;
        return true;
    }

    bool ClipResidencyTable::CheckInvariants() const
    {
        // Free runs and resident intervals must tile [0, capacity) exactly.
        std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
        std::uint64_t                                        freeTotal = 0;
        for (const auto& [start, len] : mFreeRuns)
        {
            if (len == 0)
                return false;
            freeTotal += len;
            spans.emplace_back(start, len);
        }
        if (freeTotal + mUsedSamples != mSampleCapacity)
            return false;

        std::uint32_t     resident = 0;
        std::size_t       unpinned = 0;
        std::vector<bool> seen(mEntries.size(), false);
        for (std::uint32_t h = 0; h < mEntries.size(); ++h)
        {
            const auto& e = mEntries[h];
            if (!e.resident)
                continue;
            ++resident;
            if (e.key == 0 || e.sampleCount == 0)
                return false;
            if (Find(e.key) != h)
                return false;
            if (!e.pinned)
                ++unpinned;
            spans.emplace_back(e.sampleBase, e.sampleCount);
        }
        if (resident != mResident || mKeyIndex.size() != mResident)
            return false;

        std::sort(spans.begin(), spans.end());
        std::uint64_t cursor = 0;
        for (const auto& [start, len] : spans)
        {
            if (start != cursor)
                return false;
            cursor += len;
        }
        if (cursor != mSampleCapacity)
            return false;

        // Free headers and residents partition the header space.
        std::size_t freeHeaderCount = 0;
        for (const auto h : mFreeHeaders)
        {
            if (h >= mEntries.size() || mEntries[h].resident || seen[h])
                return false;
            seen[h] = true;
            ++freeHeaderCount;
        }
        if (freeHeaderCount + resident != mEntries.size())
            return false;

        // LRU holds exactly the unpinned residents, with consistent links.
        std::size_t   listed = 0;
        std::uint32_t prev   = kNone;
        for (auto h = mLruHead; h != kNone; h = mEntries[h].lruNext)
        {
            const auto& e = mEntries[h];
            if (!e.resident || e.pinned || e.lruPrev != prev)
                return false;
            prev = h;
            if (++listed > mEntries.size())
                return false;
        }
        if (prev != mLruTail || listed != unpinned)
            return false;
        return true;
    }

} // namespace FREYA_NAMESPACE
