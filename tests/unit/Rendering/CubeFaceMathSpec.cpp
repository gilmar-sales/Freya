#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

#include "Freya/Internal/CubeFaceMath.hpp"
#include <Freya/Math/Math.hpp>

namespace
{
    using fra::CubeFaceDirection;
    using fra::CubeMipChainFloatCount;
    using fra::CubeTexel;
    using fra::DirectionToCubeTexel;
    using fra::kCubeFaceCount;

    constexpr float kEps = 1e-4f;

    bool Near(const fra::Vec3& a, const fra::Vec3& b, float eps = kEps)
    {
        return fra::Length(a - b) < eps;
    }
} // namespace

TEST(CubeFaceMathSpec, FaceCentresPointAlongTheAxes)
{
    const fra::Vec3 expected[kCubeFaceCount] = {
        { 1, 0, 0 },  { -1, 0, 0 }, { 0, 1, 0 },
        { 0, -1, 0 }, { 0, 0, 1 },  { 0, 0, -1 },
    };
    for (std::uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        EXPECT_TRUE(Near(CubeFaceDirection(face, 0.5f, 0.5f), expected[face]))
            << "face " << face;
    }
}

TEST(CubeFaceMathSpec, DirectionsAreUnit)
{
    for (std::uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        for (float u : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
        {
            for (float v : { 0.0f, 0.3f, 1.0f })
            {
                EXPECT_NEAR(fra::Length(CubeFaceDirection(face, u, v)), 1.0f,
                            kEps);
            }
        }
    }
}

TEST(CubeFaceMathSpec, TexelRoundTripsThroughDirection)
{
    for (std::uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        for (float u : { 0.1f, 0.4f, 0.5f, 0.9f })
        {
            for (float v : { 0.2f, 0.5f, 0.8f })
            {
                const CubeTexel t =
                    DirectionToCubeTexel(CubeFaceDirection(face, u, v));
                EXPECT_EQ(t.face, face);
                EXPECT_NEAR(t.u, u, kEps);
                EXPECT_NEAR(t.v, v, kEps);
            }
        }
    }
}

TEST(CubeFaceMathSpec, DirectionRoundTripsIgnoringLength)
{
    const fra::Vec3 dirs[] = {
        { 0.3f, -0.7f, 0.64f },
        { -0.9f, 0.1f, -0.2f },
        { 0.05f, 0.99f, -0.1f },
        { -0.4f, -0.4f, -0.8f },
    };
    for (const fra::Vec3& d : dirs)
    {
        const CubeTexel t = DirectionToCubeTexel(d * 7.5f);
        EXPECT_TRUE(
            Near(CubeFaceDirection(t.face, t.u, t.v), fra::Normalize(d)));
    }
}

TEST(CubeFaceMathSpec, MatchesVulkanPositiveXFaceTable)
{
    // Vulkan spec table: +X major axis gives s = (-rz / |rx| + 1) / 2 and
    // t = (-ry / |rx| + 1) / 2. For (1, 0, 0.5): s = 0.25, t = 0.5.
    const CubeTexel t = DirectionToCubeTexel({ 1.0f, 0.0f, 0.5f });
    EXPECT_EQ(t.face, 0u);
    EXPECT_NEAR(t.u, 0.25f, kEps);
    EXPECT_NEAR(t.v, 0.5f, kEps);
}

TEST(CubeFaceMathSpec, MatchesVulkanPositiveYFaceTable)
{
    // +Y major axis: s = rx / |ry|, t = rz / |ry| (both remapped to [0,1]).
    const CubeTexel t = DirectionToCubeTexel({ 0.5f, 1.0f, -0.5f });
    EXPECT_EQ(t.face, 2u);
    EXPECT_NEAR(t.u, 0.75f, kEps);
    EXPECT_NEAR(t.v, 0.25f, kEps);
}

TEST(CubeFaceMathSpec, MipChainCountsSixFacesPerMip)
{
    // 128, 64, ..., 1: sum of side^2 is 21845, four floats each, six faces.
    EXPECT_EQ(CubeMipChainFloatCount(128, 8), std::size_t { 21845 } * 24);
    EXPECT_EQ(CubeMipChainFloatCount(1, 1), std::size_t { 24 });
    EXPECT_EQ(CubeMipChainFloatCount(4, 5),
              std::size_t { 16 + 4 + 1 + 1 + 1 } * 24);
}
