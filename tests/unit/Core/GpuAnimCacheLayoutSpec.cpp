#include <Freya/Core/Gpu/GpuAnimCacheLayout.hpp>

#include <gtest/gtest.h>

#include <cstdint>

namespace
{
    constexpr std::uint32_t kFloatStride  = 48;
    constexpr std::uint32_t kQuantStride  = 16;
    constexpr std::uint32_t kHeaderStride = 16;
    constexpr std::uint64_t kMiB          = 1024ull * 1024ull;
    constexpr std::uint64_t kLimit        = 128ull * kMiB;
} // namespace

TEST(GpuAnimCacheLayout, DefaultsReproduceLegacyPoolSizes)
{
    const auto f = fra::ResolveGpuAnimCacheLayout(
        32, 3 * kMiB, kFloatStride, kHeaderStride, kLimit);
    ASSERT_TRUE(f.has_value()) << f.error();
    EXPECT_EQ(f->clipCapacity, 32u);
    EXPECT_EQ(f->sampleCapacity, 65536u);
    EXPECT_EQ(f->sampleBytes, 3 * kMiB);

    const auto q = fra::ResolveGpuAnimCacheLayout(
        32, 3 * kMiB, kQuantStride, kHeaderStride, kLimit);
    ASSERT_TRUE(q.has_value()) << q.error();
    EXPECT_EQ(q->sampleCapacity, 196608u);
}

TEST(GpuAnimCacheLayout, DefaultPoolHoldsSevenThousandSampleClipOnBothFormats)
{
    // 120 frames x 64 joints = 7680 samples: the case the plan says must fit.
    const auto f = fra::ResolveGpuAnimCacheLayout(
        32, 3 * kMiB, kFloatStride, kHeaderStride, kLimit);
    const auto q = fra::ResolveGpuAnimCacheLayout(
        32, 3 * kMiB, kQuantStride, kHeaderStride, kLimit);
    ASSERT_TRUE(f && q);
    EXPECT_GE(f->sampleCapacity, 120u * 64u);
    EXPECT_GE(q->sampleCapacity, 120u * 64u);
}

TEST(GpuAnimCacheLayout, FirstValidationTargetFitsQuantizedBudget)
{
    // 256 clips x 60 frames x 64 joints = 983,040 samples, 15 MiB quantized.
    const auto q = fra::ResolveGpuAnimCacheLayout(
        256, 16 * kMiB, kQuantStride, kHeaderStride, kLimit);
    ASSERT_TRUE(q.has_value()) << q.error();
    EXPECT_GE(q->sampleCapacity, 256u * 60u * 64u);
}

TEST(GpuAnimCacheLayout, RejectsInvalidConfigurationsWithDiagnostics)
{
    EXPECT_FALSE(fra::ResolveGpuAnimCacheLayout(
        0, 3 * kMiB, kFloatStride, kHeaderStride, kLimit));
    EXPECT_FALSE(fra::ResolveGpuAnimCacheLayout(
        fra::kGpuAnimMaxClipCapacity + 1, 3 * kMiB, kFloatStride, kHeaderStride,
        kLimit));
    EXPECT_FALSE(fra::ResolveGpuAnimCacheLayout(
        32, 47, kFloatStride, kHeaderStride, kLimit));
    EXPECT_FALSE(fra::ResolveGpuAnimCacheLayout(
        32, 256 * kMiB, kFloatStride, kHeaderStride, kLimit));
    EXPECT_FALSE(
        fra::ResolveGpuAnimCacheLayout(32, 3 * kMiB, 0, kHeaderStride, kLimit));
}

TEST(GpuAnimCacheLayout, RoundsDownToWholeSamplesAndReservesNullHeader)
{
    const auto r = fra::ResolveGpuAnimCacheLayout(
        8, 100, kFloatStride, kHeaderStride, kLimit);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r->sampleCapacity, 2u);
    EXPECT_EQ(r->sampleBytes, 96u);
    EXPECT_EQ(r->headerBytes, 9u * kHeaderStride);
}

TEST(GpuAnimCacheLayout, SkeletonCapacityIsValidatedAgainstLimits)
{
    constexpr std::uint64_t kSlot = 128ull * 64ull;

    const auto ok = fra::ResolveGpuAnimSkeletonCapacity(1024, kSlot, kLimit);
    ASSERT_TRUE(ok.has_value()) << ok.error();
    EXPECT_EQ(*ok, 1024u);

    EXPECT_FALSE(fra::ResolveGpuAnimSkeletonCapacity(0, kSlot, kLimit));
    EXPECT_FALSE(fra::ResolveGpuAnimSkeletonCapacity(
        fra::kGpuAnimMaxSkeletonCapacity + 1, kSlot, kLimit));
    EXPECT_FALSE(fra::ResolveGpuAnimSkeletonCapacity(1024, kSlot, kMiB));
}
