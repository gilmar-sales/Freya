#include "Freya/Containers/SlotMap.hpp"
#include "Freya/Containers/SlotRecycleQueue.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using Handle = fra::AssetHandle<fra::MeshTag>;
    using Map    = fra::SlotMap<int, Handle>;
} // namespace

TEST(SlotMap, InsertFindAndSize)
{
    Map        map("test", 0);
    const auto a = map.Insert(10);
    const auto b = map.Insert(20);

    EXPECT_TRUE(a.IsValid());
    EXPECT_TRUE(b.IsValid());
    EXPECT_NE(a, b);
    EXPECT_EQ(map.Size(), 2u);
    ASSERT_NE(map.Find(a), nullptr);
    EXPECT_EQ(*map.Find(a), 10);
    EXPECT_EQ(*map.Find(b), 20);
}

TEST(SlotMap, NullAndOutOfRangeHandlesResolveToNothing)
{
    Map map("test", 0);
    map.Insert(1);
    EXPECT_EQ(map.Find(Handle {}), nullptr);
    EXPECT_FALSE(map.Contains(Handle {}));
    EXPECT_EQ(map.Find(Handle(99, 1)), nullptr);
}

TEST(SlotMap, ReleasedHandleIsStaleEvenBeforeRecycle)
{
    Map        map("test", 0);
    const auto h = map.Insert(7);

    EXPECT_TRUE(map.Release(h));
    EXPECT_FALSE(map.Contains(h));
    EXPECT_EQ(map.Find(h), nullptr);
    EXPECT_FALSE(map.Release(h)) << "double release must be rejected";
    EXPECT_EQ(map.Size(), 0u);
}

TEST(SlotMap, IndexIsNotReusedUntilRecycled)
{
    Map        map("test", 0);
    const auto a = map.Insert(1);
    map.Release(a);

    const auto b = map.Insert(2);
    EXPECT_NE(b.Index(), a.Index())
        << "released slot must wait for Recycle before reuse";

    map.Recycle(a.Index());
    const auto c = map.Insert(3);
    EXPECT_EQ(c.Index(), a.Index());
    EXPECT_NE(c.Generation(), a.Generation());
}

TEST(SlotMap, RecycledSlotRejectsOldHandleButAcceptsNew)
{
    Map        map("test", 0);
    const auto old = map.Insert(1);
    map.Remove(old);

    const auto fresh = map.Insert(2);
    ASSERT_EQ(fresh.Index(), old.Index());

    EXPECT_FALSE(map.Contains(old));
    EXPECT_EQ(map.Find(old), nullptr);
    ASSERT_NE(map.Find(fresh), nullptr);
    EXPECT_EQ(*map.Find(fresh), 2);
}

TEST(SlotMap, RecycleOfLiveSlotIsIgnored)
{
    Map        map("test", 0);
    const auto h = map.Insert(4);
    map.Recycle(h.Index());

    const auto next = map.Insert(5);
    EXPECT_NE(next.Index(), h.Index())
        << "a live slot must never be handed out twice";
    EXPECT_EQ(*map.Find(h), 4);
    EXPECT_EQ(*map.Find(next), 5);
}

TEST(SlotMap, CapacityExhaustionThrowsWithName)
{
    Map map("TexturePool: heap", 2);
    map.Insert(1);
    map.Insert(2);
    try
    {
        map.Insert(3);
        FAIL() << "expected capacity error";
    }
    catch (const std::runtime_error& ex)
    {
        const std::string what = ex.what();
        EXPECT_NE(what.find("TexturePool: heap"), std::string::npos);
        EXPECT_NE(what.find("capacity 2"), std::string::npos);
    }
}

TEST(SlotMap, CapacityCountsReleasedButNotRecycledSlots)
{
    Map        map("test", 1);
    const auto h = map.Insert(1);
    map.Release(h);
    EXPECT_THROW(map.Insert(2), std::runtime_error);

    map.Recycle(h.Index());
    EXPECT_NO_THROW(map.Insert(3));
}

TEST(SlotMap, ForEachVisitsOnlyLiveElements)
{
    Map        map("test", 0);
    const auto a = map.Insert(1);
    map.Insert(2);
    map.Insert(3);
    map.Remove(a);

    std::vector<int> seen;
    map.ForEach([&](Handle, int& value) { seen.push_back(value); });
    EXPECT_EQ(seen, (std::vector<int> { 2, 3 }));
}

TEST(SlotRecycleQueue, DrainReturnsEveryPushedIndexOnce)
{
    fra::SlotRecycleQueue queue;
    queue.Push(3);
    queue.Push(7);

    std::vector<std::uint32_t> drained;
    queue.Drain([&](std::uint32_t index) { drained.push_back(index); });
    EXPECT_EQ(drained, (std::vector<std::uint32_t> { 3, 7 }));

    drained.clear();
    queue.Drain([&](std::uint32_t index) { drained.push_back(index); });
    EXPECT_TRUE(drained.empty());
}
