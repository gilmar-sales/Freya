#include <Freya/Core/Gpu/StaticInstanceStore.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace
{
    using fra::SceneInstance;
    using fra::SceneInstanceFlags;
    using fra::SceneInstanceUpload;
    using fra::StaticInstanceStore;

    constexpr std::uint32_t kFrames      = 2;
    constexpr std::uint32_t kDoubleMat   = 5;
    constexpr std::uint32_t kSingleMat   = 0;
    constexpr std::uint32_t kGranuleSize = 1024;

    /// One upload. Materials in `gDoubleSided` answer double-sided.
    SceneInstanceUpload Up(const std::uint32_t entityId,
                           const std::uint32_t material  = kSingleMat,
                           const fra::Vec3     scale     = { 1, 1, 1 },
                           const std::uint32_t technique = 0)
    {
        SceneInstanceUpload u {};
        u.entityId        = entityId;
        u.material        = fra::MaterialHandle(material, 1);
        u.mesh            = fra::MeshHandle(1, 1);
        u.techniqueId     = technique;
        u.transform.scale = scale;
        return u;
    }

    std::vector<SceneInstanceUpload> Batch(
        const std::vector<std::uint32_t>& ids,
        const std::uint32_t               material = kSingleMat)
    {
        std::vector<SceneInstanceUpload> out;
        for (const auto id : ids)
            out.push_back(Up(id, material));
        return out;
    }

    /// Slot of `entityId` among the live (not Hidden) records, or -1.
    std::int64_t SlotOf(const StaticInstanceStore& store,
                        const std::uint32_t        entityId)
    {
        const auto all = store.Instances();
        for (std::size_t i = 0; i < all.size(); ++i)
        {
            if (!fra::HasFlag(all[i].flags, SceneInstanceFlags::Hidden) &&
                all[i].entityId == entityId)
                return static_cast<std::int64_t>(i);
        }
        return -1;
    }

    /// The record of `entityId` (must be live).
    SceneInstance Live(const StaticInstanceStore& store,
                       const std::uint32_t        entityId)
    {
        const auto slot = SlotOf(store, entityId);
        EXPECT_GE(slot, 0);
        return store.Instances()[static_cast<std::size_t>(slot)];
    }

    /// Entity ids of the live records, in slot order.
    std::vector<std::uint32_t> LiveIds(const StaticInstanceStore& store)
    {
        std::vector<std::uint32_t> ids;
        for (const auto& inst : store.Instances())
        {
            if (!fra::HasFlag(inst.flags, SceneInstanceFlags::Hidden))
                ids.push_back(inst.entityId);
        }
        return ids;
    }

    struct Fixture
    {
        std::unordered_set<std::uint32_t> doubleSided;
        StaticInstanceStore store { kFrames,
                                    [this](const std::uint32_t material) {
                                        return doubleSided.contains(material);
                                    } };
    };
} // namespace

TEST(StaticInstanceStore, CreateUpdateAndDestroyKeepTheLiveSet)
{
    Fixture f;
    auto&   store = f.store;

    const auto handle = store.Create(Batch({ 1, 2, 3, 4 }));
    ASSERT_TRUE(handle.IsValid());
    EXPECT_EQ(LiveIds(store), (std::vector<std::uint32_t> { 1, 2, 3, 4 }));

    // Smaller: the rest of the range becomes Hidden holes.
    ASSERT_TRUE(store.Update(handle, Batch({ 9 })));
    EXPECT_EQ(LiveIds(store), (std::vector<std::uint32_t> { 9 }));
    const auto first = static_cast<std::size_t>(SlotOf(store, 9));
    for (std::size_t i = 1; i < 5; ++i)
    {
        EXPECT_TRUE(fra::HasFlag(
            store.Instances()[first + i].flags, SceneInstanceFlags::Hidden));
    }

    // Larger: the batch moves or grows, and the live set is exact.
    ASSERT_TRUE(store.Update(handle, Batch({ 5, 6, 7, 8, 10, 11 })));
    EXPECT_EQ(LiveIds(store),
              (std::vector<std::uint32_t> { 5, 6, 7, 8, 10, 11 }));

    ASSERT_TRUE(store.Destroy(handle));
    EXPECT_TRUE(LiveIds(store).empty());
}

TEST(StaticInstanceStore, CapacityGrowsInGranulesAndReturnsToZero)
{
    Fixture f;
    auto&   store = f.store;
    EXPECT_EQ(store.Capacity(), 0u);

    const auto a = store.Create(Batch({ 1, 2, 3 }));
    EXPECT_EQ(store.Capacity(), kGranuleSize);

    // 1100 live need 1375 slots with slack: grows to 1.5x, rounded up.
    std::vector<std::uint32_t> ids;
    for (std::uint32_t i = 0; i < 1100; ++i)
        ids.push_back(100 + i);
    const auto b = store.Create(Batch(ids));
    EXPECT_EQ(store.Capacity(), 2u * kGranuleSize);
    EXPECT_EQ(store.Capacity() % kGranuleSize, 0u);

    ASSERT_TRUE(store.Destroy(a));
    ASSERT_TRUE(store.Destroy(b));
    EXPECT_EQ(store.Capacity(), 0u);
    EXPECT_TRUE(store.Instances().empty());
}

TEST(StaticInstanceStore, EmptyBatchIsValidAndOwnsNothing)
{
    Fixture    f;
    auto&      store = f.store;
    const auto h     = store.Create({});
    ASSERT_TRUE(h.IsValid());
    EXPECT_EQ(store.Capacity(), 0u);
    EXPECT_TRUE(store.Update(h, Batch({ 1, 2 })));
    EXPECT_EQ(LiveIds(store), (std::vector<std::uint32_t> { 1, 2 }));
    EXPECT_TRUE(store.Update(h, {}));
    EXPECT_EQ(store.Capacity(), 0u);
    EXPECT_TRUE(store.Destroy(h));
}

TEST(StaticInstanceStore, DestroyedRangeIsReusedFirstFit)
{
    Fixture    f;
    auto&      store = f.store;
    const auto a     = store.Create(Batch({ 1, 2, 3 }));
    const auto b     = store.Create(Batch({ 4, 5, 6 }));
    (void) b;
    const auto slotA = SlotOf(store, 1);
    ASSERT_EQ(slotA, 0);

    ASSERT_TRUE(store.Destroy(a));
    const auto c = store.Create(Batch({ 9 }));
    (void) c;
    EXPECT_EQ(SlotOf(store, 9), slotA);
}

TEST(StaticInstanceStore, FreeRangesMergeWithNeighbours)
{
    Fixture f;
    auto&   store = f.store;
    // Each batch of 4 owns 5 slots (25% slack): [0,5) [5,10) [10,15) [15,20).
    const auto a = store.Create(Batch({ 1, 2, 3, 4 }));
    const auto b = store.Create(Batch({ 5, 6, 7, 8 }));
    const auto c = store.Create(Batch({ 9, 10, 11, 12 }));
    const auto d = store.Create(Batch({ 13, 14, 15, 16 }));
    (void) d;
    ASSERT_EQ(SlotOf(store, 9), 10);

    // Freeing A and C leaves two holes; freeing B joins all three into
    // [0, 15), which fits a 12-instance batch (15 slots with slack).
    ASSERT_TRUE(store.Destroy(a));
    ASSERT_TRUE(store.Destroy(c));
    ASSERT_TRUE(store.Destroy(b));
    const auto e = store.Create(
        Batch({ 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111 }));
    (void) e;
    EXPECT_EQ(SlotOf(store, 100), 0);
    EXPECT_EQ(SlotOf(store, 13), 15);
}

TEST(StaticInstanceStore, VisibilityTogglesHiddenAndRestoresFlags)
{
    Fixture    f;
    auto&      store = f.store;
    const auto h     = store.Create(Batch({ 7 }));

    const auto slot     = static_cast<std::size_t>(SlotOf(store, 7));
    const auto original = store.Instances()[slot].flags;
    EXPECT_TRUE(fra::HasFlag(original, SceneInstanceFlags::CastShadows));
    EXPECT_FALSE(fra::HasFlag(original, SceneInstanceFlags::Hidden));

    ASSERT_TRUE(store.SetVisible(h, false));
    auto hidden = store.Instances()[slot].flags;
    EXPECT_TRUE(fra::HasFlag(hidden, SceneInstanceFlags::Hidden));
    EXPECT_FALSE(fra::HasFlag(hidden, SceneInstanceFlags::CastShadows));
    EXPECT_TRUE(LiveIds(store).empty());

    ASSERT_TRUE(store.SetVisible(h, true));
    EXPECT_EQ(store.Instances()[slot].flags, original);
    EXPECT_EQ(LiveIds(store), (std::vector<std::uint32_t> { 7 }));

    // An Update of a hidden batch keeps it hidden.
    ASSERT_TRUE(store.SetVisible(h, false));
    ASSERT_TRUE(store.Update(h, Batch({ 8 })));
    EXPECT_TRUE(LiveIds(store).empty());
}

TEST(StaticInstanceStore, OldAndForeignHandlesAreRejected)
{
    Fixture f;
    Fixture other;

    const auto h       = f.store.Create(Batch({ 1 }));
    const auto foreign = other.store.Create(Batch({ 1 }));
    EXPECT_FALSE(f.store.Update(foreign, Batch({ 2 })));
    EXPECT_FALSE(f.store.SetVisible(foreign, false));
    EXPECT_FALSE(f.store.Destroy(foreign));

    ASSERT_TRUE(f.store.Destroy(h));
    EXPECT_FALSE(f.store.Update(h, Batch({ 3 })));
    EXPECT_FALSE(f.store.SetVisible(h, false));
    EXPECT_FALSE(f.store.Destroy(h));

    // The slot index may be reused, but the generation never repeats.
    const auto again = f.store.Create(Batch({ 4 }));
    EXPECT_EQ(again.Index(), h.Index());
    EXPECT_NE(again.Generation(), h.Generation());
    EXPECT_FALSE(f.store.Destroy(h));
    EXPECT_TRUE(f.store.Destroy(again));

    EXPECT_FALSE(f.store.Destroy(fra::StaticInstancesHandle {}));
    EXPECT_FALSE(f.store.Update(fra::StaticInstancesHandle {}, {}));
}

TEST(StaticInstanceStore, DirtyRangesAreIndependentPerFrame)
{
    Fixture    f;
    auto&      store = f.store;
    const auto h     = store.Create(Batch({ 1, 2 }));
    (void) h;

    // Frame 0 syncs; frame 1 still has the whole change to copy.
    EXPECT_FALSE(store.TakeDirty(0).empty());
    EXPECT_TRUE(store.TakeDirty(0).empty());
    EXPECT_FALSE(store.TakeDirty(1).empty());
    EXPECT_TRUE(store.TakeDirty(1).empty());

    // An identical Update still dirties the batch.
    const auto before = store.Revision();
    ASSERT_TRUE(store.Update(h, Batch({ 1, 2 })));
    EXPECT_GT(store.Revision(), before);
    EXPECT_FALSE(store.TakeDirty(0).empty());
    EXPECT_FALSE(store.TakeDirty(1).empty());
}

TEST(StaticInstanceStore, DirtyRangesAreSortedMergedAndClipped)
{
    Fixture    f;
    auto&      store = f.store;
    const auto a     = store.Create(Batch({ 1, 2, 3 }));
    const auto b     = store.Create(Batch({ 4, 5, 6 }));
    (void) store.TakeDirty(0);

    ASSERT_TRUE(store.Destroy(a));
    ASSERT_TRUE(store.Update(b, Batch({ 4, 5, 6 })));
    const auto ranges = store.TakeDirty(0);
    ASSERT_FALSE(ranges.empty());
    for (std::size_t i = 0; i < ranges.size(); ++i)
    {
        EXPECT_LE(ranges[i].first + ranges[i].count, store.Capacity());
        if (i > 0)
            EXPECT_GT(ranges[i].first,
                      ranges[i - 1].first + ranges[i - 1].count);
    }
}

TEST(StaticInstanceStore, MarkAllDirtyCoversTheWholeRegion)
{
    Fixture f;
    auto&   store = f.store;
    (void) store.Create(Batch({ 1, 2, 3 }));
    (void) store.TakeDirty(1);

    store.MarkAllDirty(1);
    const auto ranges = store.TakeDirty(1);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].first, 0u);
    EXPECT_EQ(ranges[0].count, store.Capacity());
}

TEST(StaticInstanceStore, CountsAndMaskUseVisibleBatchesOnly)
{
    Fixture f;
    f.doubleSided.insert(kDoubleMat);
    auto& store = f.store;

    std::vector<SceneInstanceUpload> ups = {
        Up(1, kSingleMat),
        Up(2, kDoubleMat),
        Up(3, kSingleMat, { 1, 1, 1 }, 2),
    };
    const auto h = store.Create(ups);

    EXPECT_EQ(store.SingleSidedCount(), 2u);
    EXPECT_EQ(store.TechniqueMask(), (1u << 0) | (1u << 2));

    ASSERT_TRUE(store.SetVisible(h, false));
    EXPECT_EQ(store.SingleSidedCount(), 0u);
    EXPECT_EQ(store.TechniqueMask(), 0u);
}

TEST(StaticInstanceStore, MirroredScaleIsDoubleSided)
{
    Fixture                          f;
    auto&                            store = f.store;
    std::vector<SceneInstanceUpload> ups   = {
        Up(1, kSingleMat, { -1, 1, 1 }),
        Up(2, kSingleMat),
    };
    (void) store.Create(ups);

    EXPECT_TRUE(
        fra::HasFlag(Live(store, 1).flags, SceneInstanceFlags::DoubleSided));
    EXPECT_FALSE(
        fra::HasFlag(Live(store, 2).flags, SceneInstanceFlags::DoubleSided));
    EXPECT_EQ(store.SingleSidedCount(), 1u);
}

TEST(StaticInstanceStore, MaterialSidednessChangeIsPickedUpByRefresh)
{
    Fixture f;
    auto&   store = f.store;
    (void) store.Create(Batch({ 1, 2 }, kSingleMat));
    EXPECT_EQ(store.SingleSidedCount(), 2u);
    (void) store.TakeDirty(0);
    const auto before = store.Revision();

    // Material 0 becomes double-sided: every batch instance follows.
    f.doubleSided.insert(kSingleMat);
    store.RefreshSidedness();
    EXPECT_EQ(store.SingleSidedCount(), 0u);
    EXPECT_GT(store.Revision(), before);
    EXPECT_FALSE(store.TakeDirty(0).empty());
    for (const auto& inst : store.Instances())
    {
        if (fra::HasFlag(inst.flags, SceneInstanceFlags::Hidden))
            continue;
        EXPECT_TRUE(fra::HasFlag(inst.flags, SceneInstanceFlags::DoubleSided));
    }

    // Nothing changed: no revision bump, no dirt.
    const auto settled = store.Revision();
    store.RefreshSidedness();
    EXPECT_EQ(store.Revision(), settled);
    EXPECT_TRUE(store.TakeDirty(0).empty());
}

TEST(StaticInstanceStore, UploadedFlagsAreRigidAndStaticOnly)
{
    Fixture f;
    auto&   store = f.store;
    auto    up    = Up(3, kSingleMat);
    up.flags = SceneInstanceFlags::Translucent | SceneInstanceFlags::Skinned |
               SceneInstanceFlags::Hidden | SceneInstanceFlags::DoubleSided |
               SceneInstanceFlags::Static;
    up.boneOffset = 4;
    up.boneCount  = 2;
    (void) store.Create(std::vector { up });

    const auto inst = Live(store, 3);
    EXPECT_FALSE(fra::HasFlag(inst.flags, SceneInstanceFlags::Skinned));
    EXPECT_EQ(inst.boneOffset, fra::kNoSkin);
    EXPECT_TRUE(fra::HasFlag(inst.flags, SceneInstanceFlags::Translucent));
    EXPECT_TRUE(fra::HasFlag(inst.flags, SceneInstanceFlags::Static));
    EXPECT_FALSE(fra::HasFlag(inst.flags, SceneInstanceFlags::Hidden));
}

TEST(StaticInstanceStore, BlendMaterialsAreRoutedToTheTranslucentPass)
{
    std::unordered_set<std::uint32_t> blended { kDoubleMat };
    StaticInstanceStore store { kFrames, [](std::uint32_t) { return false; },
                                [&blended](const std::uint32_t material) {
                                    return blended.contains(material);
                                } };
    (void) store.Create(std::vector { Up(1, kDoubleMat), Up(2, kSingleMat) });

    const auto translucent = [&store](const std::uint32_t entityId) {
        return fra::HasFlag(Live(store, entityId).flags,
                            SceneInstanceFlags::Translucent);
    };
    EXPECT_TRUE(translucent(1));
    EXPECT_FALSE(translucent(2));

    // The material turns opaque: the flag the store added goes away.
    blended.clear();
    store.RefreshSidedness();
    EXPECT_FALSE(translucent(1));
}
