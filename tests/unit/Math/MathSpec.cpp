#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

#include <type_traits>

namespace
{
    constexpr float kEps = 1e-5f;

    void ExpectNear(const fra::Vec3& a, const fra::Vec3& b)
    {
        EXPECT_NEAR(a.x, b.x, kEps);
        EXPECT_NEAR(a.y, b.y, kEps);
        EXPECT_NEAR(a.z, b.z, kEps);
    }

    void ExpectNear(const fra::Mat4& a, const fra::Mat4& b)
    {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                EXPECT_NEAR(a[i][j], b[i][j], kEps);
    }
} // namespace

// Layout must match GLSL / the former glm types for direct GPU upload.
static_assert(sizeof(fra::Vec2) == 8);
static_assert(sizeof(fra::Vec3) == 12);
static_assert(sizeof(fra::Vec4) == 16);
static_assert(sizeof(fra::Mat3) == 36);
static_assert(sizeof(fra::Mat4) == 64);
static_assert(sizeof(fra::Quat) == 16);
static_assert(std::is_trivially_copyable_v<fra::Mat4>);
static_assert(fra::Dot(fra::Vec3(1, 2, 3), fra::Vec3(4, 5, 6)) == 32.0f);
static_assert(fra::Cross(fra::Vec3(1, 0, 0), fra::Vec3(0, 1, 0)) ==
              fra::Vec3(0, 0, 1));
static_assert(fra::Mat4::Identity() * fra::Mat4::Identity() ==
              fra::Mat4::Identity());

TEST(Math, VectorBasics)
{
    const fra::Vec3 a(3, 0, 4);
    EXPECT_FLOAT_EQ(fra::Length(a), 5.0f);
    ExpectNear(fra::Normalize(a), { 0.6f, 0.0f, 0.8f });
    ExpectNear(fra::Mix(fra::Vec3(0), fra::Vec3(2), 0.5f), { 1, 1, 1 });
    EXPECT_FLOAT_EQ(fra::Distance(fra::Vec2(0, 0), fra::Vec2(3, 4)), 5.0f);
}

TEST(Math, Mat4InverseRoundTrip)
{
    fra::Mat4 m({ 2, 0, 0, 0 }, { 0, 3, 1, 0 }, { 0, -1, 4, 0 },
                { 5, 6, 7, 1 });
    ExpectNear(m * fra::Inverse(m), fra::Mat4::Identity());
}

TEST(Math, Mat4TransposeIsInvolution)
{
    fra::Mat4 m({ 1, 2, 3, 4 }, { 5, 6, 7, 8 }, { 9, 10, 11, 12 },
                { 13, 14, 15, 16 });
    EXPECT_EQ(fra::Transpose(fra::Transpose(m)), m);
}

TEST(Math, Mat3InverseRoundTrip)
{
    fra::Mat3       m({ 2, 0, 1 }, { 0, 3, 0 }, { 1, 0, 4 });
    const fra::Mat3 r = m * fra::Inverse(m);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            EXPECT_NEAR(r[i][j], i == j ? 1.0f : 0.0f, kEps);
}

TEST(Math, QuatRotatesAroundAxis)
{
    const fra::Quat q = fra::AngleAxis(fra::HalfPi, { 0, 0, 1 });
    ExpectNear(q * fra::Vec3(1, 0, 0), { 0, 1, 0 });
    ExpectNear(fra::ToMat3(q) * fra::Vec3(1, 0, 0), { 0, 1, 0 });
}

TEST(Math, QuatMat3RoundTrip)
{
    const fra::Quat q =
        fra::Normalize(fra::AngleAxis(1.1f, fra::Normalize({ 1, 2, 3 })));
    const fra::Quat r = fra::ToQuat(fra::ToMat3(q));
    EXPECT_NEAR(std::abs(fra::Dot(q, r)), 1.0f, kEps);
}

TEST(Math, SlerpEndpointsAndMidpoint)
{
    const fra::Quat a = fra::Quat::Identity();
    const fra::Quat b = fra::AngleAxis(fra::HalfPi, { 0, 1, 0 });
    EXPECT_NEAR(fra::Dot(fra::Slerp(a, b, 0.0f), a), 1.0f, kEps);
    EXPECT_NEAR(fra::Dot(fra::Slerp(a, b, 1.0f), b), 1.0f, kEps);
    const fra::Quat mid = fra::AngleAxis(fra::HalfPi * 0.5f, { 0, 1, 0 });
    EXPECT_NEAR(fra::Dot(fra::Slerp(a, b, 0.5f), mid), 1.0f, kEps);
}

// Mat4 product and inverse use std::simd at run time and scalar code in
// constant evaluation; both paths must agree.
namespace
{
    constexpr fra::Mat4 kSimdA { { 7, 1, 2, 0.5f },
                                 { 0.25f, 6, 1, 1.5f },
                                 { 2, 0.5f, 8, 0.75f },
                                 { 3, 4, 5, 9 } };
    constexpr fra::Mat4 kSimdB { { 1, 2, 3, 4 },
                                 { -5, 6, -7, 8 },
                                 { 9, -10, 11, -12 },
                                 { 0.5f, 0.25f, -0.75f, 1 } };
} // namespace

TEST(Math, Mat4SimdProductMatchesScalar)
{
    constexpr fra::Mat4 expected = kSimdA * kSimdB;
    fra::Mat4           a = kSimdA, b = kSimdB;
    ExpectNear(a * b, expected);
    a *= a; // aliasing
    constexpr fra::Mat4 squared = kSimdA * kSimdA;
    ExpectNear(a, squared);
}

TEST(Math, Mat4SimdInverseMatchesScalar)
{
    constexpr fra::Mat4 expected = fra::Inverse(kSimdA);
    const fra::Mat4     a        = kSimdA;
    ExpectNear(fra::Inverse(a), expected);
    ExpectNear(a * fra::Inverse(a), fra::Mat4::Identity());
}

TEST(Math, Mat4SimdInverseTransposeMatchesScalar)
{
    constexpr fra::Mat4 expected = fra::InverseTranspose(kSimdA);
    const fra::Mat4     a        = kSimdA;
    ExpectNear(fra::InverseTranspose(a), expected);
    ExpectNear(fra::InverseTranspose(a), fra::Transpose(fra::Inverse(a)));
}

TEST(Math, EulerAnglesCompose)
{
    const fra::Vec3 e(0.3f, -0.7f, 1.9f);
    const fra::Quat q =
        fra::AngleAxis(e.z, { 0, 0, 1 }) * fra::AngleAxis(e.y, { 0, 1, 0 }) *
        fra::AngleAxis(e.x, { 1, 0, 0 });
    EXPECT_NEAR(std::abs(fra::Dot(q, fra::FromEulerAngles(e))), 1.0f, kEps);
    ExpectNear(fra::ToEulerAngles(q), e);
}

TEST(Math, EulerAnglesRoundTripSweep)
{
    // Includes the gimbal-lock poles (yaw = +-90 degrees).
    for (int pitch = -180; pitch <= 180; pitch += 15)
        for (int yaw = -90; yaw <= 90; yaw += 15)
            for (int roll = -180; roll <= 180; roll += 15)
            {
                const fra::Quat q = fra::FromEulerAngles(
                    { fra::Radians(float(pitch)), fra::Radians(float(yaw)),
                      fra::Radians(float(roll)) });
                const fra::Quat r = fra::FromEulerAngles(fra::ToEulerAngles(q));
                EXPECT_NEAR(std::abs(fra::Dot(q, r)), 1.0f, 1e-5f)
                    << pitch << ' ' << yaw << ' ' << roll;
            }
}
