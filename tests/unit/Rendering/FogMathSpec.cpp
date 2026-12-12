#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

#include "Freya/Core/Lighting/FogMath.hpp"

namespace
{
    using fra::FogHenyeyGreenstein;
    using fra::FogOpticalDepth;
    using fra::FogTransmittance;
    using fra::kFogAnisotropy;

    /// Midpoint Riemann sum of the same density the shader integrates. The
    /// closed form has to agree with it, which is the check on the algebra.
    float NumericOpticalDepth(float density, float heightFalloff,
                              float baseHeight, float originY, float dirY,
                              float distance)
    {
        constexpr int kSteps = 200000;
        const float   ds     = distance / static_cast<float>(kSteps);
        double        sum    = 0.0;
        for (int i = 0; i < kSteps; ++i)
        {
            const double s = (static_cast<double>(i) + 0.5) * ds;
            const double y = originY + dirY * s;
            sum += density * std::exp(-heightFalloff * (y - baseHeight)) * ds;
        }
        return static_cast<float>(sum);
    }
} // namespace

TEST(FogMathSpec, ZeroDistanceHasNoOpticalDepth)
{
    EXPECT_FLOAT_EQ(FogOpticalDepth(0.05f, 0.2f, 0.0f, 3.0f, 0.5f, 0.0f), 0.0f);
}

TEST(FogMathSpec, UniformFogIsDensityTimesDistance)
{
    // heightFalloff 0 removes the height term, leaving a constant medium.
    const float od = FogOpticalDepth(0.03f, 0.0f, 0.0f, 50.0f, -0.7f, 120.0f);
    EXPECT_NEAR(od, 0.03f * 120.0f, 1e-4f);
}

TEST(FogMathSpec, HorizontalRayAtBaseHeightIsDensityTimesDistance)
{
    // At baseHeight the density is `density`; a horizontal ray keeps it there.
    const float od = FogOpticalDepth(0.04f, 0.5f, 2.0f, 2.0f, 0.0f, 60.0f);
    EXPECT_NEAR(od, 0.04f * 60.0f, 1e-4f);
}

TEST(FogMathSpec, ClosedFormMatchesNumericIntegralAcrossRays)
{
    struct Case
    {
        float dirY;
        float originY;
    };
    const Case cases[] = {
        { 0.0f, 5.0f },   { -0.5f, 5.0f }, { 0.5f, 5.0f },
        { -0.9f, -3.0f }, { 0.9f, 12.0f },
    };

    for (const auto& c : cases)
    {
        const float density = 0.05f;
        const float falloff = 0.2f;
        const float base    = 0.0f;
        const float dist    = 80.0f;

        const float closed =
            FogOpticalDepth(density, falloff, base, c.originY, c.dirY, dist);
        const float numeric = NumericOpticalDepth(
            density, falloff, base, c.originY, c.dirY, dist);
        EXPECT_NEAR(closed, numeric, 1e-3f * std::max(numeric, 1.0f))
            << "dirY=" << c.dirY << " originY=" << c.originY;
    }
}

TEST(FogMathSpec, DownwardRayAccumulatesMoreThanUpwardFromSameHeight)
{
    // Density rises toward the ground, so looking down through fog is denser
    // than looking up from the same height.
    const float down = FogOpticalDepth(0.05f, 0.3f, 0.0f, 4.0f, -0.8f, 50.0f);
    const float up   = FogOpticalDepth(0.05f, 0.3f, 0.0f, 4.0f, 0.8f, 50.0f);
    EXPECT_GT(down, up);
}

TEST(FogMathSpec, AboveBaseHeightIsThinnerThanAtBase)
{
    const float atBase = FogOpticalDepth(0.05f, 0.25f, 0.0f, 0.0f, 0.0f, 40.0f);
    const float high = FogOpticalDepth(0.05f, 0.25f, 0.0f, 20.0f, 0.0f, 40.0f);
    EXPECT_LT(high, atBase);
}

TEST(FogMathSpec, TransmittanceIsOneWithoutFogAndDecreasesWithDistance)
{
    EXPECT_FLOAT_EQ(FogTransmittance(0.0f), 1.0f);

    float previous = 1.0f;
    for (float d = 10.0f; d <= 400.0f; d += 10.0f)
    {
        const float t =
            FogTransmittance(FogOpticalDepth(0.02f, 0.1f, 0.0f, 1.0f, 0.2f, d));
        EXPECT_GT(t, 0.0f);
        EXPECT_LE(t, previous);
        previous = t;
    }
}

TEST(FogMathSpec, ExtremeRayStaysFiniteAndOpaque)
{
    // Looking straight down a long way: the clamp keeps the integral finite
    // and the transmittance collapses to zero instead of NaN.
    const float od = FogOpticalDepth(0.5f, 1.0f, 0.0f, 0.0f, -1.0f, 1.0e4f);
    EXPECT_TRUE(std::isfinite(od));
    EXPECT_FLOAT_EQ(FogTransmittance(od), 0.0f);
}

TEST(FogMathSpec, HenyeyGreensteinIsNormalisedOverTheSphere)
{
    // Integrate over the sphere: 2*pi * integral over mu in [-1, 1].
    constexpr int kSteps = 100000;
    double        sum    = 0.0;
    const double  dmu    = 2.0 / kSteps;
    for (int i = 0; i < kSteps; ++i)
    {
        const double mu = -1.0 + (i + 0.5) * dmu;
        sum +=
            FogHenyeyGreenstein(static_cast<float>(mu), kFogAnisotropy) * dmu;
    }
    EXPECT_NEAR(2.0 * 3.14159265358979 * sum, 1.0, 1e-3);
}

TEST(FogMathSpec, HenyeyGreensteinPeaksTowardTheLight)
{
    const float forward  = FogHenyeyGreenstein(1.0f, kFogAnisotropy);
    const float backward = FogHenyeyGreenstein(-1.0f, kFogAnisotropy);
    EXPECT_GT(forward, backward);
    EXPECT_GT(forward, FogHenyeyGreenstein(0.0f, kFogAnisotropy));
}

TEST(FogMathSpec, IsotropicPhaseIsOneOverFourPi)
{
    EXPECT_NEAR(FogHenyeyGreenstein(0.3f, 0.0f), 1.0f / (4.0f * 3.14159265f),
                1e-6f);
}
