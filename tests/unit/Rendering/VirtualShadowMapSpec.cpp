#include "Freya/Core/Passes/VirtualShadowMapLayout.hpp"

#include <gtest/gtest.h>

#include <cstddef>

// The uniform block is declared by VSM_UNIFORM_BODY in
// Shaders/Include/vsm.inc (std140); the level records by VsmLevel (std430).
TEST(VirtualShadowMap, GpuLayoutsMatchGlsl)
{
    static_assert(offsetof(fra::VsmUniformBuffer, lightView) == 0);
    static_assert(offsetof(fra::VsmUniformBuffer, invViewProj) == 64);
    static_assert(offsetof(fra::VsmUniformBuffer, lightDir) == 128);
    static_assert(offsetof(fra::VsmUniformBuffer, cameraPos) == 144);
    static_assert(offsetof(fra::VsmUniformBuffer, info) == 160);
    static_assert(offsetof(fra::VsmUniformBuffer, extent) == 176);
    static_assert(offsetof(fra::VsmUniformBuffer, bias) == 192);
    static_assert(offsetof(fra::VsmUniformBuffer, control) == 208);
    static_assert(offsetof(fra::VsmUniformBuffer, lod) == 224);
    static_assert(offsetof(fra::VsmUniformBuffer, limits) == 240);
    static_assert(sizeof(fra::VsmUniformBuffer) == 256);

    static_assert(offsetof(fra::VsmLevelGpu, viewProj) == 0);
    static_assert(offsetof(fra::VsmLevelGpu, origin) == 64);
    static_assert(offsetof(fra::VsmLevelGpu, originPage) == 80);
    static_assert(offsetof(fra::VsmLevelGpu, info) == 96);
    static_assert(offsetof(fra::VsmLevelGpu, axis) == 112);
    static_assert(sizeof(fra::VsmLevelGpu) == 128);
}

TEST(VirtualShadowMap, PageLayoutConstants)
{
    // Sun: 64x64 pages of 128^2 texels, an 8192^2 virtual map per level.
    static_assert(fra::kVsmVirtualSize == 8192u);
    static_assert(fra::kVsmVirtualSize == fra::kVsmRasterSize);
    static_assert(fra::kVsmPagesPerLevel == 4096u);
    // Clipmap slots wrap with "& (pagesPerAxis - 1)".
    static_assert((fra::kVsmPagesPerAxis & (fra::kVsmPagesPerAxis - 1)) == 0);

    // Local views: 32^2 + 16^2 + 8^2 + 4^2 + 2^2 + 1 pages (vsm.inc says
    // 1365).
    static_assert(fra::kVsmLocalViewEntries == 1365u);
    static_assert((fra::kVsmLocalPagesPerAxis >> (fra::kVsmLocalMips - 1)) ==
                  1u);
    static_assert(
        fra::kVsmMaxLevels ==
        fra::kVsmLevelCount + fra::kVsmMaxLocalViews * fra::kVsmLocalMips);
    static_assert(fra::kVsmTotalEntries ==
                  fra::kVsmLevelCount * fra::kVsmPagesPerLevel +
                      fra::kVsmMaxLocalViews * fra::kVsmLocalViewEntries);
    // Page rects pack into 8 bits per coordinate.
    static_assert(fra::kVsmPagesPerAxis <= 256u);

    // The finest sun texel is ~1 mm; the coarsest window ~16 km.
    EXPECT_NEAR(fra::kVsmFirstLevelWidth / fra::kVsmVirtualSize, 0.001f,
                0.0005f);
    EXPECT_GT(fra::kVsmFirstLevelWidth *
                  static_cast<float>(1u << (fra::kVsmLevelCount - 1)),
              10000.0f);
}

TEST(VirtualShadowMap, DispatchRangeIncludesAllMipsWithinBudget)
{
    EXPECT_EQ(fra::VsmEntryCount(0), fra::kVsmDirectionalEntries);
    EXPECT_EQ(fra::VsmEntryCount(6), 57342u);
    EXPECT_EQ(fra::VsmEntryCount(24), 81912u);
    EXPECT_EQ(fra::VsmEntryCount(64), fra::kVsmTotalEntries);
}

TEST(VirtualShadowMap, PointLightsRequireSixContiguousSlots)
{
    fra::VsmViewSlots slots;
    EXPECT_EQ(slots.Find(6, 5), fra::kVsmNoView);
    EXPECT_EQ(slots.Find(6, 6), 0u);
    slots.Reserve(3, 1);
    EXPECT_EQ(slots.Find(6, 9), fra::kVsmNoView);
    EXPECT_EQ(slots.Find(6, 10), 4u);
    EXPECT_EQ(slots.Find(1, 9), 0u);
    slots.Reserve(30, 6);
    slots.Reserve(63, 1);
    EXPECT_EQ(slots.occupied, (1ull << 63) | (63ull << 30) | 8ull);
}
