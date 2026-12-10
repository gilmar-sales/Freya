#include <Freya/Scene/AssetHandle.hpp>

#include <gtest/gtest.h>

#include <type_traits>
#include <unordered_set>

TEST(AssetHandle, DefaultIsNullAndGenerationZeroIsNull)
{
    constexpr fra::MeshHandle null;
    constexpr fra::MeshHandle zeroIndexLive(0, 1);
    constexpr fra::MeshHandle zeroGenerationNull(0, 0);
    static_assert(!null.IsValid());
    static_assert(zeroIndexLive.IsValid());
    static_assert(!zeroGenerationNull.IsValid());
    EXPECT_FALSE(static_cast<bool>(null));
    EXPECT_TRUE(static_cast<bool>(zeroIndexLive));
    EXPECT_EQ(zeroIndexLive.Index(), 0u);
    EXPECT_EQ(zeroIndexLive.Generation(), 1u);
}

TEST(AssetHandle, EqualityRequiresSameIndexAndGeneration)
{
    const fra::MeshHandle a(5, 1);
    const fra::MeshHandle sameSlotNewGeneration(5, 2);
    const fra::MeshHandle otherSlot(6, 1);
    EXPECT_EQ(a, fra::MeshHandle(5, 1));
    EXPECT_NE(a, sameSlotNewGeneration);
    EXPECT_NE(a, otherSlot);
    EXPECT_NE(a, fra::MeshHandle {});
}

TEST(AssetHandle, HashAndSetDistinguishReusedSlots)
{
    const fra::MeshHandle               stale(5, 1);
    const fra::MeshHandle               reused(5, 2);
    std::unordered_set<fra::MeshHandle> handles { stale, reused,
                                                  fra::MeshHandle(5, 1) };
    EXPECT_EQ(handles.size(), 2u);
    EXPECT_TRUE(handles.contains(stale));
    EXPECT_TRUE(handles.contains(reused));
    EXPECT_EQ(std::hash<fra::MeshHandle> {}(stale),
              std::hash<fra::MeshHandle> {}(fra::MeshHandle(5, 1)));
}

TEST(AssetHandle, LayoutIsEightBytes)
{
    static_assert(sizeof(fra::MeshHandle) == 8);
    static_assert(sizeof(fra::TextureHandle) == 8);
    SUCCEED();
}

TEST(AssetHandle, TagsPreventAccidentalCrossPoolConversions)
{
    static_assert(!std::is_convertible_v<fra::MeshHandle, fra::MaterialHandle>);
    static_assert(!std::is_convertible_v<fra::TextureHandle, fra::MeshHandle>);
    static_assert(!std::is_convertible_v<std::uint32_t, fra::MeshHandle>);
    SUCCEED();
}
