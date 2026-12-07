#include "Freya/Core/Passes/VirtualShadowMapLayout.hpp"

#include <gtest/gtest.h>

#include <cstddef>

// The uniform block is declared by VSM_UNIFORM_BODY in
// Shaders/Include/vsm.inc (std140); these offsets must match it.
TEST(VirtualShadowMap, UniformLayoutMatchesGlslStd140)
{
    static_assert(offsetof(fra::VsmUniformBuffer, lightView) == 0);
    static_assert(offsetof(fra::VsmUniformBuffer, invViewProj) == 64);
    static_assert(offsetof(fra::VsmUniformBuffer, lightDir) == 128);
    static_assert(offsetof(fra::VsmUniformBuffer, cameraPos) == 144);
    static_assert(offsetof(fra::VsmUniformBuffer, info) == 160);
    static_assert(offsetof(fra::VsmUniformBuffer, extent) == 176);
    static_assert(offsetof(fra::VsmUniformBuffer, bias) == 192);
    static_assert(offsetof(fra::VsmUniformBuffer, control) == 208);
    static_assert(offsetof(fra::VsmUniformBuffer, levels) == 224);
    static_assert(sizeof(fra::VsmLevelGpu) == 32);
    static_assert(sizeof(fra::VsmUniformBuffer) % 256 == 0);
}

TEST(VirtualShadowMap, PageLayoutConstants)
{
    // 64x64 pages of 128^2 texels: an 8192^2 virtual map per level.
    static_assert(fra::kVsmVirtualSize == 8192u);
    static_assert(fra::kVsmPagesPerLevel == 4096u);
    static_assert(fra::kVsmTotalEntries ==
                  fra::kVsmLevelCount * fra::kVsmPagesPerLevel);
    // Page-table slots wrap with "& (pagesPerAxis - 1)".
    static_assert((fra::kVsmPagesPerAxis & (fra::kVsmPagesPerAxis - 1)) == 0);
    // Physical page indices live in the low 16 bits of an entry.
    static_assert(4096u <= 0xFFFFu);
    // The finest level's texel is ~1 mm; the coarsest window ~16 km.
    EXPECT_NEAR(fra::kVsmFirstLevelWidth / fra::kVsmVirtualSize, 0.001f,
                0.0005f);
    EXPECT_GT(fra::kVsmFirstLevelWidth *
                  static_cast<float>(1u << (fra::kVsmLevelCount - 1)),
              10000.0f);
}
