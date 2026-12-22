#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

#include <cmath>

namespace
{
    constexpr float kEps = 1e-5f;

    void ExpectNear(const fra::Vec3& a, const fra::Vec3& b, float eps = kEps)
    {
        EXPECT_NEAR(a.x, b.x, eps);
        EXPECT_NEAR(a.y, b.y, eps);
        EXPECT_NEAR(a.z, b.z, eps);
    }
} // namespace

TEST(Interpolation, InverseLerpAndRemap)
{
    EXPECT_FLOAT_EQ(fra::InverseLerp(10.0f, 20.0f, 15.0f), 0.5f);
    EXPECT_FLOAT_EQ(fra::InverseLerp(10.0f, 20.0f, 30.0f), 2.0f);
    EXPECT_FLOAT_EQ(fra::InverseLerp(3.0f, 3.0f, 5.0f), 0.0f);
    EXPECT_FLOAT_EQ(fra::Remap(5.0f, 0.0f, 10.0f, -1.0f, 1.0f), 0.0f);
}

TEST(Interpolation, SmoothStepEdgesAndMidpoint)
{
    EXPECT_FLOAT_EQ(fra::SmoothStep(0.0f, 1.0f, -1.0f), 0.0f);
    EXPECT_FLOAT_EQ(fra::SmoothStep(0.0f, 1.0f, 2.0f), 1.0f);
    EXPECT_FLOAT_EQ(fra::SmoothStep(0.0f, 1.0f, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(fra::SmootherStep(0.0f, 1.0f, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(fra::SmootherStep(2.0f, 4.0f, 9.0f), 1.0f);
}

TEST(Interpolation, RepeatAndPingPong)
{
    EXPECT_NEAR(fra::Repeat(5.5f, 2.0f), 1.5f, kEps);
    EXPECT_NEAR(fra::Repeat(-0.5f, 2.0f), 1.5f, kEps);
    EXPECT_NEAR(fra::PingPong(0.5f, 1.0f), 0.5f, kEps);
    EXPECT_NEAR(fra::PingPong(1.5f, 1.0f), 0.5f, kEps);
    EXPECT_NEAR(fra::PingPong(2.5f, 1.0f), 0.5f, kEps);
}

TEST(Interpolation, MoveTowardsNeverOvershoots)
{
    EXPECT_FLOAT_EQ(fra::MoveTowards(0.0f, 10.0f, 3.0f), 3.0f);
    EXPECT_FLOAT_EQ(fra::MoveTowards(9.0f, 10.0f, 3.0f), 10.0f);
    EXPECT_FLOAT_EQ(fra::MoveTowards(0.0f, -10.0f, 3.0f), -3.0f);
    ExpectNear(fra::MoveTowards(fra::Vec3 { 0 }, { 10, 0, 0 }, 4.0f),
               { 4, 0, 0 });
    ExpectNear(fra::MoveTowards(fra::Vec3 { 0 }, { 1, 0, 0 }, 4.0f),
               { 1, 0, 0 });
    ExpectNear(fra::MoveTowards(fra::Vec3 { 2 }, { 2, 2, 2 }, 1.0f),
               { 2, 2, 2 });
}

TEST(Interpolation, ExpDecayIsFrameRateIndependent)
{
    const float lambda = 8.0f;
    float       a      = 0.0f;
    for (int i = 0; i < 60; ++i)
        a = fra::ExpDecay(a, 1.0f, lambda, 1.0f / 60.0f);
    float b = 0.0f;
    for (int i = 0; i < 144; ++i)
        b = fra::ExpDecay(b, 1.0f, lambda, 1.0f / 144.0f);
    EXPECT_NEAR(a, b, 1e-4f);
    EXPECT_NEAR(a, 1.0f - std::exp(-lambda), 1e-4f);
}

TEST(Interpolation, SmoothDampConvergesWithoutOvershoot)
{
    float pos = 0.0f;
    float vel = 0.0f;
    float max = 0.0f;
    for (int i = 0; i < 600; ++i)
    {
        pos = fra::SmoothDamp(pos, 5.0f, vel, 0.3f, 1.0f / 60.0f);
        max = std::max(max, pos);
    }
    EXPECT_NEAR(pos, 5.0f, 1e-3f);
    EXPECT_LE(max, 5.0f + 1e-4f);
}

TEST(Interpolation, SmoothDampRespectsMaxSpeed)
{
    float pos = 0.0f;
    float vel = 0.0f;
    pos       = fra::SmoothDamp(pos, 100.0f, vel, 0.3f, 0.1f, 2.0f);
    EXPECT_LE(pos, 0.1f * 2.0f + 1e-4f);
}

TEST(Interpolation, CurvesHitEndpoints)
{
    const fra::Vec3 a { 0, 0, 0 }, b { 1, 2, 3 }, c { 4, 2, 0 }, d { 6, 0, 1 };
    ExpectNear(fra::Bezier(a, b, c, d, 0.0f), a);
    ExpectNear(fra::Bezier(a, b, c, d, 1.0f), d);
    ExpectNear(fra::CatmullRom(a, b, c, d, 0.0f), b);
    ExpectNear(fra::CatmullRom(a, b, c, d, 1.0f), c);
    ExpectNear(fra::Hermite(a, b, c, d, 0.0f), a);
    ExpectNear(fra::Hermite(a, b, c, d, 1.0f), c);
}

TEST(Interpolation, NlerpTakesShortestArc)
{
    const fra::Quat a = fra::AngleAxis(0.0f, { 0, 1, 0 });
    const fra::Quat b = -fra::AngleAxis(0.5f, { 0, 1, 0 }); // same rotation
    const fra::Quat m = fra::Nlerp(a, b, 0.5f);
    ExpectNear(m * fra::Vec3 { 1, 0, 0 },
               fra::AngleAxis(0.25f, { 0, 1, 0 }) * fra::Vec3 { 1, 0, 0 },
               1e-3f);
}

TEST(Interpolation, RotateTowardsStepsAndClamps)
{
    const fra::Quat a = fra::Quat::Identity();
    const fra::Quat b = fra::AngleAxis(1.0f, { 0, 1, 0 });
    EXPECT_NEAR(fra::Angle(a, fra::RotateTowards(a, b, 0.25f)), 0.25f, 1e-4f);
    EXPECT_NEAR(fra::Angle(b, fra::RotateTowards(a, b, 5.0f)), 0.0f, 1e-3f);
    EXPECT_NEAR(fra::Angle(b, fra::RotateTowards(b, b, 1.0f)), 0.0f, 1e-3f);
}

TEST(Interpolation, FromToMapsVector)
{
    const fra::Vec3 a = fra::Normalize(fra::Vec3 { 1, 2, 3 });
    const fra::Vec3 b = fra::Normalize(fra::Vec3 { -2, 0.5f, 1 });
    ExpectNear(fra::FromTo(a, b) * a, b, 1e-4f);
    ExpectNear(fra::FromTo(a, a) * a, a, 1e-4f);
    ExpectNear(fra::FromTo(a, -a) * a, -a, 1e-4f);
    const fra::Vec3 x { 1, 0, 0 };
    ExpectNear(fra::FromTo(x, -x) * x, -x, 1e-4f);
}

TEST(Interpolation, LookRotationFacesForward)
{
    const fra::Vec3 fwd = fra::Normalize(fra::Vec3 { 1, 0.5f, -2 });
    const fra::Quat q   = fra::LookRotation(fwd);
    ExpectNear(q * fra::Vec3 { 0, 0, -1 }, fwd, 1e-4f);
    // Up stays in the plane of world up and forward.
    const fra::Vec3 up = q * fra::Vec3 { 0, 1, 0 };
    EXPECT_GT(up.y, 0.0f);
    EXPECT_NEAR(fra::Dot(up, fwd), 0.0f, 1e-4f);
}

TEST(Interpolation, LookRotationDegenerateInputsGiveIdentity)
{
    EXPECT_EQ(fra::LookRotation({ 0, 0, 0 }), fra::Quat::Identity());
    EXPECT_EQ(fra::LookRotation({ 0, 3, 0 }), fra::Quat::Identity());
}
