#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

#include "Freya/Core/Passes/AutoExposureMath.hpp"

namespace
{
    using fra::AutoExposureAdapt;
    using fra::AutoExposureAverageLog2Luminance;
    using fra::AutoExposureBin;
    using fra::AutoExposureBinLog2Luminance;
    using fra::AutoExposureFactor;
    using fra::AutoExposureParams;
    using fra::AutoExposureResolve;
    using fra::AutoExposureTargetEv;
    using fra::kAutoExposureBins;
    using fra::kAutoExposureKey;

    constexpr float kMinL = -8.0f;
    constexpr float kMaxL = 4.0f;
    /// Width of one bin in log2 luminance (12 EV / 256).
    constexpr float kBinWidth = (kMaxL - kMinL) / kAutoExposureBins;

    using Histogram = std::array<std::uint32_t, kAutoExposureBins>;

    Histogram UniformScene(const float log2Lum, const std::uint32_t pixels)
    {
        Histogram histogram {};
        histogram[AutoExposureBin(log2Lum, kMinL, kMaxL)] = pixels;
        return histogram;
    }
} // namespace

TEST(AutoExposureMathSpec, BinClampsOutsideTheRange)
{
    EXPECT_EQ(AutoExposureBin(-100.0f, kMinL, kMaxL), 0u);
    EXPECT_EQ(AutoExposureBin(100.0f, kMinL, kMaxL), kAutoExposureBins - 1);
    EXPECT_EQ(
        AutoExposureBin(std::numeric_limits<float>::quiet_NaN(), kMinL, kMaxL),
        0u);
}

TEST(AutoExposureMathSpec, BinCentreRoundTripsWithinOneBin)
{
    for (std::uint32_t bin = 0; bin < kAutoExposureBins; bin += 17)
    {
        const float centre = AutoExposureBinLog2Luminance(bin, kMinL, kMaxL);
        EXPECT_EQ(AutoExposureBin(centre, kMinL, kMaxL), bin);
    }
}

TEST(AutoExposureMathSpec, UniformSceneAveragesToItsLuminance)
{
    const float log2Lum = std::log2(0.5f);
    const auto  average = AutoExposureAverageLog2Luminance(
        UniformScene(log2Lum, 1000), kMinL, kMaxL, 0.5f, 0.95f);
    EXPECT_NEAR(average, log2Lum, kBinWidth);
}

TEST(AutoExposureMathSpec, HalfBlackHalfBrightIgnoresTheDarkTail)
{
    // 50% black (bin 0), 50% at lum 1.0. The 50%-95% window covers only the
    // bright half, so the dark pixels do not drag the average down.
    Histogram histogram {};
    histogram[0]                                   = 500;
    histogram[AutoExposureBin(0.0f, kMinL, kMaxL)] = 500;

    const auto average =
        AutoExposureAverageLog2Luminance(histogram, kMinL, kMaxL, 0.5f, 0.95f);
    EXPECT_NEAR(average, 0.0f, kBinWidth);
}

TEST(AutoExposureMathSpec, FullWindowIncludesEveryPixel)
{
    // Same scene over 0%..100%: the average is pulled toward the dark half.
    Histogram histogram {};
    histogram[0]                                   = 500;
    histogram[AutoExposureBin(0.0f, kMinL, kMaxL)] = 500;

    const auto average =
        AutoExposureAverageLog2Luminance(histogram, kMinL, kMaxL, 0.0f, 1.0f);
    EXPECT_LT(average, -1.0f);
}

TEST(AutoExposureMathSpec, EmptyHistogramFallsBackToMinimum)
{
    const Histogram empty {};
    EXPECT_FLOAT_EQ(
        AutoExposureAverageLog2Luminance(empty, kMinL, kMaxL, 0.5f, 0.95f),
        kMinL);
}

TEST(AutoExposureMathSpec, MiddleGreyNeedsNoAdjustment)
{
    const float ev =
        AutoExposureTargetEv(std::log2(kAutoExposureKey), 0.0f, -8.0f, 4.0f);
    EXPECT_NEAR(ev, 0.0f, 1e-5f);
    EXPECT_NEAR(AutoExposureFactor(ev), 1.0f, 1e-5f);
}

TEST(AutoExposureMathSpec, TargetIsKeyOverLuminance)
{
    // Scene at lum 0.045: the factor that maps it to 0.18 is 4 (2 EV).
    const float ev = AutoExposureTargetEv(std::log2(0.045f), 0.0f, -8.0f, 4.0f);
    EXPECT_NEAR(AutoExposureFactor(ev), 0.18f / 0.045f, 1e-3f);
}

TEST(AutoExposureMathSpec, TargetClampsToTheEvRange)
{
    // Black scene would ask for a huge boost; it stops at maxEv.
    EXPECT_FLOAT_EQ(AutoExposureTargetEv(-30.0f, 0.0f, -8.0f, 4.0f), 4.0f);
    // Blinding scene stops at minEv.
    EXPECT_FLOAT_EQ(AutoExposureTargetEv(30.0f, 0.0f, -8.0f, 4.0f), -8.0f);
}

TEST(AutoExposureMathSpec, CompensationShiftsTheTarget)
{
    const float base = AutoExposureTargetEv(0.0f, 0.0f, -8.0f, 4.0f);
    const float plus = AutoExposureTargetEv(0.0f, 1.0f, -8.0f, 4.0f);
    EXPECT_NEAR(plus - base, 1.0f, 1e-5f);
}

TEST(AutoExposureMathSpec, ZeroDeltaKeepsTheState)
{
    EXPECT_FLOAT_EQ(AutoExposureAdapt(0.3f, 2.0f, 0.0f, 2.0f, 1.0f), 0.3f);
}

TEST(AutoExposureMathSpec, AdaptMovesTowardTheTargetWithoutOvershoot)
{
    const float next = AutoExposureAdapt(0.0f, 2.0f, 1.0f / 60.0f, 2.0f, 1.0f);
    EXPECT_GT(next, 0.0f);
    EXPECT_LT(next, 2.0f);
}

TEST(AutoExposureMathSpec, BrighterSpeedIsUsedWhenTargetIsAbove)
{
    // Same step, different direction: rising uses speedUp (faster).
    const float up   = AutoExposureAdapt(0.0f, 1.0f, 0.1f, 4.0f, 1.0f);
    const float down = AutoExposureAdapt(0.0f, -1.0f, 0.1f, 4.0f, 1.0f);
    EXPECT_GT(std::abs(up), std::abs(down));
}

TEST(AutoExposureMathSpec, ConvergesToTargetInAFewSeconds)
{
    // 0.045 lum: target +2 EV. The metered value is the bin centre, so the
    // expected factor is taken from it. At 60 Hz, 5 s is far past the time
    // constant.
    const float log2Lum   = std::log2(0.045f);
    const auto  histogram = UniformScene(log2Lum, 4096);
    const float centre    = AutoExposureBinLog2Luminance(
        AutoExposureBin(log2Lum, kMinL, kMaxL), kMinL, kMaxL);
    const float expected =
        AutoExposureFactor(std::log2(kAutoExposureKey) - centre);

    AutoExposureParams params;
    float              ev = 0.0f;
    for (int frame = 0; frame < 300; ++frame)
        ev = AutoExposureResolve(histogram, params, ev, 1.0f / 60.0f);

    EXPECT_NEAR(AutoExposureFactor(ev), expected, 1e-3f * expected);
    EXPECT_NEAR(expected, 4.0f, 4.0f * kBinWidth); // sanity: about 2 EV
}

TEST(AutoExposureMathSpec, ConvergenceIsMonotonic)
{
    const auto         histogram = UniformScene(std::log2(0.045f), 4096);
    AutoExposureParams params;
    float              ev   = 0.0f;
    float              prev = ev;
    for (int frame = 0; frame < 120; ++frame)
    {
        ev = AutoExposureResolve(histogram, params, ev, 1.0f / 60.0f);
        EXPECT_GE(ev, prev - 1e-6f); // no flicker: it only climbs here
        prev = ev;
    }
}

TEST(AutoExposureMathSpec, DarkeningAdaptsSlowerThanBrightening)
{
    AutoExposureParams params; // speedUp 2, speedDown 1
    const auto         dark     = UniformScene(std::log2(0.01f), 4096);
    const auto         bright   = UniformScene(std::log2(1.0f), 4096);
    const float        dt       = 0.1f;
    const float        brighten = AutoExposureResolve(dark, params, 0.0f, dt);
    const float        darken   = AutoExposureResolve(bright, params, 0.0f, dt);
    EXPECT_GT(std::abs(brighten), std::abs(darken));
}

// Physical: the range is in EV100 and the result is the total exposure.
TEST(AutoExposureMath, PhysicalResolveExposesTheMeteredEv100)
{
    AutoExposureParams params;
    params.minLog2Lum     = -7.0f;
    params.maxLog2Lum     = 15.0f;
    params.minEv          = -4.0f;
    params.maxEv          = 18.0f;
    params.preExposure    = 1.0f;
    params.manualEv100    = 9.0f;
    params.snap           = true;
    params.compensationEv = 1.0f;

    std::array<std::uint32_t, kAutoExposureBins> histogram {};
    // Nothing to measure: the manual EV100.
    EXPECT_NEAR(AutoExposureResolve(histogram, params, 0.0f, 0.016f),
                1.0f - 9.0f - std::log2(1.2f), 1e-5f);

    const auto bin      = AutoExposureBin(6.0f, -7.0f, 15.0f);
    histogram[bin]      = 1000;
    const float average = AutoExposureBinLog2Luminance(bin, -7.0f, 15.0f);
    EXPECT_NEAR(AutoExposureResolve(histogram, params, 0.0f, 0.016f),
                1.0f - (average + 3.0f) - std::log2(1.2f), 1e-4f);
}
