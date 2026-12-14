#include <Freya/Core/Gpu/ClipResidencyTable.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <random>
#include <vector>

namespace
{
    using Table   = fra::ClipResidencyTable;
    using Outcome = Table::Outcome;

    Table::Request Req(std::uint64_t key, std::uint64_t frames,
                       std::uint64_t joints)
    {
        return Table::Request { .key               = key,
                                .frameCount        = frames,
                                .jointCount        = joints,
                                .sourceSampleCount = frames * joints };
    }

    Table::Request WithSource(Table::Request r, std::uint64_t source)
    {
        r.sourceSampleCount = source;
        return r;
    }

    // Requests `samples` as one frame of `samples` joints.
    Table::Request Samples(std::uint64_t key, std::uint64_t samples)
    {
        return Req(key, 1, samples);
    }

    std::map<std::uint64_t, std::uint32_t> Snapshot(const Table&  t,
                                                    std::uint64_t maxKey)
    {
        std::map<std::uint64_t, std::uint32_t> out;
        for (std::uint64_t k = 1; k <= maxKey; ++k)
        {
            const auto h = t.Find(k);
            if (h != Table::kNone)
                out[k] = h;
        }
        return out;
    }
} // namespace

TEST(ClipResidency, ExactFitFillsPoolAndMissWithoutEvictionIsClosed)
{
    Table t(4, 100);
    EXPECT_EQ(t.Ensure(Samples(1, 40), true).outcome, Outcome::Placed);
    const auto second = t.Ensure(Samples(2, 60), true);
    EXPECT_EQ(second.outcome, Outcome::Placed);
    EXPECT_EQ(second.sampleBase, 40u);
    EXPECT_EQ(t.FreeSamples(), 0u);
    EXPECT_TRUE(t.CheckInvariants());

    const auto closed = t.Ensure(Samples(3, 1), false);
    EXPECT_EQ(closed.outcome, Outcome::EvictionClosed);
    EXPECT_EQ(t.ResidentCount(), 2u);
}

TEST(ClipResidency, HitReturnsSameHeaderAndTouchesLru)
{
    Table      t(4, 100);
    const auto a = t.Ensure(Samples(1, 10), true);
    t.Ensure(Samples(2, 10), true);
    const auto again = t.Ensure(Samples(1, 10), true);
    EXPECT_EQ(again.outcome, Outcome::Hit);
    EXPECT_EQ(again.header, a.header);
    EXPECT_EQ(again.sampleBase, a.sampleBase);
    EXPECT_EQ(t.ResidentCount(), 2u);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, ReleaseOrdersCoalesceBackToOneRun)
{
    const std::vector<std::vector<int>> orders = {
        { 0, 1, 2, 3 },
        { 3, 2, 1, 0 },
        { 1, 3, 0, 2 },
        { 2, 0, 3, 1 }
    };
    for (const auto& order : orders)
    {
        Table                      t(4, 100);
        std::vector<std::uint32_t> headers;
        for (std::uint64_t k = 1; k <= 4; ++k)
            headers.push_back(t.Ensure(Samples(k, 25), true).header);

        for (const int idx : order)
        {
            EXPECT_TRUE(t.Remove(headers[idx]));
            EXPECT_TRUE(t.CheckInvariants());
        }
        EXPECT_EQ(t.FreeRunCount(), 1u);
        EXPECT_EQ(t.LargestFreeRun(), 100u);
        EXPECT_EQ(t.ResidentCount(), 0u);
    }
}

TEST(ClipResidency, MiddleHoleIsReusedByFirstFit)
{
    Table t(4, 100);
    t.Ensure(Samples(1, 25), true);
    const auto mid = t.Ensure(Samples(2, 25), true);
    t.Ensure(Samples(3, 50), true);
    EXPECT_TRUE(t.Remove(mid.header));

    const auto reuse = t.Ensure(Samples(4, 20), false);
    EXPECT_EQ(reuse.outcome, Outcome::Placed);
    EXPECT_EQ(reuse.sampleBase, 25u);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, FragmentationBlocksContiguousFitWithPinsInTheMiddle)
{
    Table t(4, 100);
    t.Ensure(Samples(1, 30), true);
    const auto pinned = t.Ensure(Samples(2, 30), true);
    t.Ensure(Samples(3, 40), true);
    EXPECT_TRUE(t.SetPinned(pinned.header, true));

    // 70 samples are free once the unpinned clips are gone, but the pin
    // splits them into [0,30) and [60,100).
    const auto frag = t.Ensure(Samples(4, 60), true);
    EXPECT_EQ(frag.outcome, Outcome::Fragmented);

    // Only 70 samples can ever be released: a larger request is pin-blocked.
    const auto pinBlocked = t.Ensure(Samples(5, 80), true);
    EXPECT_EQ(pinBlocked.outcome, Outcome::Pinned);

    EXPECT_EQ(t.ResidentCount(), 3u);
    EXPECT_NE(t.Find(2), Table::kNone);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, MultipleVictimsAreEvictedInLruOrder)
{
    Table t(8, 80);
    t.Ensure(Samples(1, 20), true); // A
    t.Ensure(Samples(2, 20), true); // B
    t.Ensure(Samples(3, 20), true); // C
    t.Ensure(Samples(4, 20), true); // D
    t.Touch(t.Find(1));             // A becomes most recent: B is oldest

    std::vector<std::uint32_t> evicted;
    const auto placed = t.Ensure(Samples(5, 50), true, &evicted);
    EXPECT_EQ(placed.outcome, Outcome::Placed);
    ASSERT_EQ(evicted.size(), 3u);
    EXPECT_EQ(t.Find(2), Table::kNone);
    EXPECT_EQ(t.Find(3), Table::kNone);
    EXPECT_EQ(t.Find(4), Table::kNone);
    EXPECT_NE(t.Find(1), Table::kNone);
    EXPECT_NE(t.Find(5), Table::kNone);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, PinnedAndLeasedClipsAreNeverVictims)
{
    Table      t(2, 1000);
    const auto a = t.Ensure(Samples(1, 10), true);
    const auto b = t.Ensure(Samples(2, 10), true);
    EXPECT_TRUE(t.SetPinned(a.header, true));
    EXPECT_TRUE(t.Lease(b.header));

    // Both headers are blocked: one pinned, one leased.
    EXPECT_EQ(t.Ensure(Samples(3, 10), true).outcome, Outcome::Busy);

    EXPECT_TRUE(t.Unlease(b.header));
    const auto got = t.Ensure(Samples(3, 10), true);
    EXPECT_EQ(got.outcome, Outcome::Placed);
    EXPECT_EQ(got.header, b.header);
    EXPECT_NE(t.Find(1), Table::kNone);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, AllHeadersPinnedReportsNoHeaderSlot)
{
    Table t(2, 1000);
    EXPECT_TRUE(t.SetPinned(t.Ensure(Samples(1, 5), true).header, true));
    EXPECT_TRUE(t.SetPinned(t.Ensure(Samples(2, 5), true).header, true));
    EXPECT_EQ(t.Ensure(Samples(3, 5), true).outcome, Outcome::NoHeaderSlot);
}

TEST(ClipResidency, LeasedResidentRefusesRemoveAndDirectPlace)
{
    Table      t(2, 100);
    const auto a = t.Ensure(Samples(1, 10), true);
    EXPECT_TRUE(t.Lease(a.header));
    EXPECT_FALSE(t.Remove(a.header));
    EXPECT_EQ(t.Place(a.header, Samples(9, 10)).outcome, Outcome::Busy);
    EXPECT_EQ(t.Find(1), a.header);
    EXPECT_TRUE(t.Unlease(a.header));
    EXPECT_TRUE(t.Remove(a.header));
}

TEST(ClipResidency, LeaseOnNonResidentHeaderFails)
{
    Table t(2, 100);
    EXPECT_FALSE(t.Lease(0));
    EXPECT_FALSE(t.Unlease(0));
    EXPECT_FALSE(t.Lease(99));
}

TEST(ClipResidency, InvalidRequestsLeaveCacheUntouched)
{
    Table t(4, 100);
    t.Ensure(Samples(1, 50), true);
    const auto before = Snapshot(t, 8);
    const auto used   = t.UsedSamples();

    EXPECT_EQ(t.Ensure(Req(0, 1, 1), true).outcome, Outcome::InvalidKey);
    EXPECT_EQ(t.Ensure(Req(2, 0, 4), true).outcome, Outcome::InvalidShape);
    EXPECT_EQ(t.Ensure(Req(2, 4, 0), true).outcome, Outcome::InvalidShape);
    EXPECT_EQ(t.Ensure(Req(2, 1ull << 32, 2), true).outcome, Outcome::Overflow);
    EXPECT_EQ(t.Ensure(Req(2, 1ull << 32, 1ull << 32), true).outcome,
              Outcome::Overflow);
    EXPECT_EQ(t.Ensure(Req(2, 101, 1), true).outcome, Outcome::ExceedsBudget);
    EXPECT_EQ(t.Ensure(WithSource(Req(2, 10, 4), 39), true).outcome,
              Outcome::SourceMismatch);

    EXPECT_EQ(t.UsedSamples(), used);
    EXPECT_EQ(Snapshot(t, 8), before);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, RejectedRequestKeepsEveryResident)
{
    Table t(4, 100);
    t.SetPinned(t.Ensure(Samples(1, 40), true).header, true);
    t.Ensure(Samples(2, 30), true);
    t.Ensure(Samples(3, 30), true);
    const auto before = Snapshot(t, 8);

    // Pinned 40 + the remaining 60 cannot host 70 even after evicting all.
    const auto r = t.Ensure(Samples(4, 70), true);
    EXPECT_FALSE(r.IsOk());
    EXPECT_EQ(Snapshot(t, 8), before);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, DuplicateKeyAndDirectPlaceRules)
{
    Table      t(4, 100);
    const auto a = t.Ensure(Samples(1, 10), true);
    EXPECT_EQ(t.Place(a.header + 1, Samples(1, 10)).outcome,
              Outcome::DuplicateKey);
    EXPECT_EQ(t.Place(9, Samples(7, 10)).outcome, Outcome::InvalidHeader);

    // Same key at its own header keeps the pin and rewrites the samples.
    EXPECT_TRUE(t.SetPinned(a.header, true));
    const auto again = t.Place(a.header, Samples(1, 10));
    EXPECT_EQ(again.outcome, Outcome::Placed);
    EXPECT_TRUE(t.Get(a.header).pinned);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, DirectPlaceFailureKeepsOldResident)
{
    Table      t(2, 100);
    const auto a = t.Ensure(Samples(1, 60), true);
    t.Ensure(Samples(2, 40), true);

    // Replacing header a with 70 samples cannot fit (only 60 are free there).
    const auto r = t.Place(a.header, Samples(3, 70));
    EXPECT_FALSE(r.IsOk());
    EXPECT_EQ(t.Get(a.header).key, 1u);
    EXPECT_EQ(t.Find(3), Table::kNone);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, DirectPlaceReplacesResidentInPlace)
{
    Table      t(2, 100);
    const auto a = t.Ensure(Samples(1, 40), true);
    const auto r = t.Place(a.header, Samples(3, 60));
    EXPECT_EQ(r.outcome, Outcome::Placed);
    EXPECT_EQ(t.Find(1), Table::kNone);
    EXPECT_EQ(t.Find(3), a.header);
    EXPECT_EQ(t.UsedSamples(), 60u);
    EXPECT_TRUE(t.CheckInvariants());
}

TEST(ClipResidency, RandomSequencesKeepInvariantsAndRejectionsAreSafe)
{
    std::mt19937_64            rng(0x5eed1234ull);
    Table                      t(12, 4096);
    std::vector<std::uint32_t> leased(t.HeaderCount(), 0);

    for (int step = 0; step < 20000; ++step)
    {
        const auto op  = rng() % 100;
        const auto key = 1 + rng() % 40;
        const auto len = 1 + rng() % 700;

        if (op < 55)
        {
            const auto                 before = Snapshot(t, 40);
            const bool                 evict  = (rng() % 4) != 0;
            std::vector<std::uint32_t> evicted;
            const auto r = t.Ensure(Samples(key, len), evict, &evicted);
            if (!r.IsOk())
            {
                EXPECT_EQ(Snapshot(t, 40), before) << "step " << step;
            }
            for (const auto h : evicted)
                EXPECT_EQ(leased[h], 0u) << "evicted a leased header";
        }
        else if (op < 65)
        {
            const auto h = t.Find(key);
            if (h != Table::kNone && t.Remove(h))
                EXPECT_EQ(leased[h], 0u);
        }
        else if (op < 75)
        {
            const auto h = t.Find(key);
            if (h != Table::kNone)
                EXPECT_TRUE(t.SetPinned(h, (rng() & 1) != 0));
        }
        else if (op < 85)
        {
            const auto h = static_cast<std::uint32_t>(rng() % t.HeaderCount());
            if (t.Lease(h))
                ++leased[h];
        }
        else if (op < 95)
        {
            const auto h = static_cast<std::uint32_t>(rng() % t.HeaderCount());
            if (t.Unlease(h))
                --leased[h];
        }
        else
        {
            const auto h = static_cast<std::uint32_t>(rng() % t.HeaderCount());
            const auto r = t.Place(h, Samples(key, len));
            if (!r.IsOk() && r.outcome == Outcome::Busy)
                EXPECT_GT(leased[h], 0u);
        }

        ASSERT_TRUE(t.CheckInvariants()) << "step " << step;
        for (std::uint32_t h = 0; h < t.HeaderCount(); ++h)
        {
            if (leased[h] > 0)
            {
                EXPECT_TRUE(t.Get(h).resident) << "leased header freed";
                EXPECT_EQ(t.Get(h).leases, leased[h]);
            }
        }
    }
}
