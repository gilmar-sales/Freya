#include <gtest/gtest.h>

#include <cmath>

#include "Freya/Core/Lighting/VolumetricMath.hpp"

namespace
{
    using fra::kVolumetricNear;
    using fra::kVolumetricSlices;
    using fra::VolumetricDepthAtSlice;
    using fra::VolumetricGridAxis;
    using fra::VolumetricSegmentTransmittance;
    using fra::VolumetricSegmentWeight;
    using fra::VolumetricSliceFromDepth;
    using fra::VolumetricTexcoordFromDepth;

    constexpr float         kFar    = 120.0f;
    constexpr std::uint32_t kSlices = kVolumetricSlices;
} // namespace

TEST(VolumetricMathSpec, FirstAndLastBoundariesAreNearAndFar)
{
    EXPECT_NEAR(VolumetricDepthAtSlice(0.0f, kVolumetricNear, kFar, kSlices),
                kVolumetricNear, 1e-5f);
    EXPECT_NEAR(
        VolumetricDepthAtSlice(static_cast<float>(kSlices), kVolumetricNear,
                               kFar, kSlices),
        kFar, 1e-3f);
}

TEST(VolumetricMathSpec, SliceAndDepthAreInverses)
{
    for (float depth = 1.0f; depth < kFar; depth *= 1.37f)
    {
        const float slice = VolumetricSliceFromDepth(depth, kVolumetricNear,
                                                     kFar, kSlices);
        const float back =
            VolumetricDepthAtSlice(slice, kVolumetricNear, kFar, kSlices);
        EXPECT_NEAR(back, depth, 1e-3f * depth) << "depth=" << depth;
    }
}

TEST(VolumetricMathSpec, SpacingIsExponential)
{
    // Equal slice counts give equal ratios: the ratio of consecutive
    // boundaries is constant.
    const float r0 = VolumetricDepthAtSlice(1.0f, kVolumetricNear, kFar,
                                            kSlices) /
                     kVolumetricNear;
    const float r1 = VolumetricDepthAtSlice(11.0f, kVolumetricNear, kFar,
                                            kSlices) /
                     VolumetricDepthAtSlice(10.0f, kVolumetricNear, kFar,
                                            kSlices);
    EXPECT_NEAR(r0, r1, 1e-4f);
    EXPECT_NEAR(r0, std::pow(kFar / kVolumetricNear, 1.0f / kSlices), 1e-4f);
}

TEST(VolumetricMathSpec, DepthsOutsideTheRangeClampToTheEnds)
{
    EXPECT_FLOAT_EQ(
        VolumetricSliceFromDepth(0.01f, kVolumetricNear, kFar, kSlices), 0.0f);
    EXPECT_FLOAT_EQ(
        VolumetricSliceFromDepth(1.0e5f, kVolumetricNear, kFar, kSlices),
        static_cast<float>(kSlices));
}

TEST(VolumetricMathSpec, TexcoordRunsZeroToOne)
{
    EXPECT_NEAR(
        VolumetricTexcoordFromDepth(kVolumetricNear, kVolumetricNear, kFar,
                                    kSlices),
        0.0f, 1e-6f);
    EXPECT_NEAR(
        VolumetricTexcoordFromDepth(kFar, kVolumetricNear, kFar, kSlices),
        1.0f, 1e-6f);
    const float mid = VolumetricTexcoordFromDepth(
        std::sqrt(kVolumetricNear * kFar), kVolumetricNear, kFar, kSlices);
    EXPECT_NEAR(mid, 0.5f, 1e-4f);
}

TEST(VolumetricMathSpec, GridFollowsTheRenderExtent)
{
    // 12-pixel columns: 1920x1080 gives the roadmap's 160 x 90 grid.
    EXPECT_EQ(VolumetricGridAxis(1920, fra::kVolumetricTilePixels), 160u);
    EXPECT_EQ(VolumetricGridAxis(1080, fra::kVolumetricTilePixels), 90u);
    // Partial columns round up; an empty axis still gets one column.
    EXPECT_EQ(VolumetricGridAxis(13, fra::kVolumetricTilePixels), 2u);
    EXPECT_EQ(VolumetricGridAxis(0, fra::kVolumetricTilePixels), 1u);
}

TEST(VolumetricMathSpec, SlicedIntegralMatchesHomogeneousClosedForm)
{
    // Uniform medium, constant in-scatter S per unit length. Integrating
    // slice by slice must match S * (1 - e^(-sigma D)) / sigma and
    // e^(-sigma D) for the transmittance.
    const float sigma = 0.04f;
    const float S     = 0.3f;
    const float D     = 90.0f;

    float acc = 0.0f;
    float T   = 1.0f;
    for (std::uint32_t i = 0; i < kSlices; ++i)
    {
        const float dt = D / static_cast<float>(kSlices);
        acc += T * S * VolumetricSegmentWeight(sigma, dt);
        T *= VolumetricSegmentTransmittance(sigma, dt);
    }

    EXPECT_NEAR(acc, S * (1.0f - std::exp(-sigma * D)) / sigma, 1e-4f);
    EXPECT_NEAR(T, std::exp(-sigma * D), 1e-5f);
}

TEST(VolumetricMathSpec, ZeroExtinctionScattersLinearlyWithDistance)
{
    EXPECT_FLOAT_EQ(VolumetricSegmentWeight(0.0f, 2.5f), 2.5f);
    EXPECT_FLOAT_EQ(VolumetricSegmentTransmittance(0.0f, 2.5f), 1.0f);
}

TEST(VolumetricMathSpec, SegmentTransmittanceIsBoundedAndMonotonic)
{
    float previous = 1.0f;
    for (float dt = 0.5f; dt < 50.0f; dt += 0.5f)
    {
        const float t = VolumetricSegmentTransmittance(0.1f, dt);
        EXPECT_GT(t, 0.0f);
        EXPECT_LE(t, previous);
        previous = t;
    }
}
