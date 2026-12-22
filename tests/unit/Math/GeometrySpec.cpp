#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

namespace
{
    constexpr float kEps = 1e-4f;

    void ExpectNear(const fra::Vec3& a, const fra::Vec3& b)
    {
        EXPECT_NEAR(a.x, b.x, kEps);
        EXPECT_NEAR(a.y, b.y, kEps);
        EXPECT_NEAR(a.z, b.z, kEps);
    }
} // namespace

TEST(Geometry, TransformMatchesMatrixAndInverse)
{
    fra::Transform t;
    t.position = { 1, 2, 3 };
    t.rotation = fra::AngleAxis(0.7f, fra::Normalize(fra::Vec3 { 1, 1, 0 }));
    t.scale    = fra::Vec3 { 2.0f };
    const fra::Vec3 p { 0.3f, -1.0f, 2.0f };

    const fra::Vec4 m = t.ToMatrix() * fra::Vec4 { p.x, p.y, p.z, 1.0f };
    ExpectNear(t.TransformPoint(p), { m.x, m.y, m.z });
    ExpectNear(t.Inverse().TransformPoint(t.TransformPoint(p)), p);
}

TEST(Geometry, TransformCompositionMatchesMatrices)
{
    fra::Transform parent, child;
    parent.position = { 5, 0, 0 };
    parent.rotation = fra::AngleAxis(1.0f, { 0, 1, 0 });
    parent.scale    = fra::Vec3 { 2.0f };
    child.position  = { 0, 1, 0 };
    child.rotation  = fra::AngleAxis(0.4f, { 1, 0, 0 });

    const fra::Mat4 expect = parent.ToMatrix() * child.ToMatrix();
    const fra::Mat4 got    = (parent * child).ToMatrix();
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            EXPECT_NEAR(got[i][j], expect[i][j], kEps);
}

TEST(Geometry, TransformDirections)
{
    fra::Transform t;
    t.rotation = fra::AngleAxis(fra::HalfPi, { 0, 1, 0 });
    ExpectNear(t.Forward(), { -1, 0, 0 });
    ExpectNear(t.Up(), { 0, 1, 0 });
}

TEST(Geometry, PlaneDistanceAndClosestPoint)
{
    const auto p = fra::Plane::FromPointNormal({ 0, 2, 0 }, { 0, 4, 0 });
    EXPECT_NEAR(p.SignedDistance({ 3, 5, 1 }), 3.0f, kEps);
    EXPECT_NEAR(p.SignedDistance({ 0, 0, 0 }), -2.0f, kEps);
    ExpectNear(p.ClosestPoint({ 3, 5, 1 }), { 3, 2, 1 });
}

TEST(Geometry, AabbBasics)
{
    fra::Aabb b = fra::Aabb::Empty();
    b.Expand(fra::Vec3 { 1, 2, 3 });
    b.Expand(fra::Vec3 { -1, 0, 5 });
    ExpectNear(b.min, { -1, 0, 3 });
    ExpectNear(b.max, { 1, 2, 5 });
    ExpectNear(b.Center(), { 0, 1, 4 });
    EXPECT_TRUE(b.Contains({ 0, 1, 4 }));
    EXPECT_FALSE(b.Contains({ 0, 3, 4 }));
    ExpectNear(b.ClosestPoint({ 9, 1, 4 }), { 1, 1, 4 });
}

TEST(Geometry, AabbTransformedContainsAllCorners)
{
    const fra::Aabb box { { -1, -2, -3 }, { 2, 1, 4 } };
    const fra::Mat4 m     = fra::Translate(fra::Mat4(1.0f), { 3, -1, 2 }) *
                            fra::Rotate(fra::Mat4(1.0f), 0.8f, { 1, 1, 0 }) *
                            fra::Scale(fra::Mat4(1.0f), { 1, 2, 0.5f });
    const fra::Aabb out   = fra::Transformed(box, m);
    fra::Aabb       brute = fra::Aabb::Empty();
    for (int i = 0; i < 8; ++i)
    {
        const fra::Vec4 c =
            m * fra::Vec4 { (i & 1) ? box.max.x : box.min.x,
                            (i & 2) ? box.max.y : box.min.y,
                            (i & 4) ? box.max.z : box.min.z, 1.0f };
        brute.Expand(fra::Vec3 { c.x, c.y, c.z });
    }
    ExpectNear(out.min, brute.min);
    ExpectNear(out.max, brute.max);
}

TEST(Geometry, OverlapTests)
{
    const fra::Aabb a { { 0, 0, 0 }, { 1, 1, 1 } };
    EXPECT_TRUE(fra::Overlaps(a, fra::Aabb { { 1, 1, 1 }, { 2, 2, 2 } }));
    EXPECT_FALSE(fra::Overlaps(a, fra::Aabb { { 1.1f, 0, 0 }, { 2, 1, 1 } }));
    EXPECT_TRUE(fra::Overlaps(fra::Sphere { { 0, 0, 0 }, 1 },
                              fra::Sphere { { 1.5f, 0, 0 }, 1 }));
    EXPECT_FALSE(fra::Overlaps(fra::Sphere { { 0, 0, 0 }, 1 },
                               fra::Sphere { { 2.5f, 0, 0 }, 1 }));
    EXPECT_TRUE(fra::Overlaps(a, fra::Sphere { { 1.5f, 0.5f, 0.5f }, 0.6f }));
    EXPECT_FALSE(fra::Overlaps(a, fra::Sphere { { 2, 2, 2 }, 1.0f }));
}

TEST(Geometry, RaycastAabb)
{
    const fra::Aabb box { { -1, -1, -1 }, { 1, 1, 1 } };
    auto            hit = fra::Raycast({ { 0, 0, 5 }, { 0, 0, -1 } }, box);
    ASSERT_TRUE(hit);
    EXPECT_NEAR(*hit, 4.0f, kEps);
    EXPECT_FALSE(fra::Raycast({ { 0, 0, 5 }, { 0, 0, 1 } }, box));
    EXPECT_FALSE(fra::Raycast({ { 3, 0, 5 }, { 0, 0, -1 } }, box));
    // Axis-parallel ray running along a face plane outside the slab.
    EXPECT_FALSE(fra::Raycast({ { 2, 0, 5 }, { 0, 0, -1 } }, box));
    hit = fra::Raycast({ { 0, 0, 0 }, { 0, 1, 0 } }, box);
    ASSERT_TRUE(hit);
    EXPECT_NEAR(*hit, 0.0f, kEps);
}

TEST(Geometry, RaycastSphere)
{
    const fra::Sphere s { { 0, 0, 0 }, 1.0f };
    auto              hit = fra::Raycast({ { 0, 0, 5 }, { 0, 0, -1 } }, s);
    ASSERT_TRUE(hit);
    EXPECT_NEAR(*hit, 4.0f, kEps);
    EXPECT_FALSE(fra::Raycast({ { 0, 0, 5 }, { 0, 0, 1 } }, s));
    EXPECT_FALSE(fra::Raycast({ { 2, 0, 5 }, { 0, 0, -1 } }, s));
}

TEST(Geometry, RaycastPlane)
{
    const auto p   = fra::Plane::FromPointNormal({ 0, 0, 0 }, { 0, 1, 0 });
    auto       hit = fra::Raycast({ { 0, 4, 0 }, { 0, -1, 0 } }, p);
    ASSERT_TRUE(hit);
    EXPECT_NEAR(*hit, 4.0f, kEps);
    EXPECT_FALSE(fra::Raycast({ { 0, 4, 0 }, { 1, 0, 0 } }, p));
    EXPECT_FALSE(fra::Raycast({ { 0, 4, 0 }, { 0, 1, 0 } }, p));
}

TEST(Geometry, RaycastTriangleDoubleSided)
{
    const fra::Vec3 a { 0, 0, 0 }, b { 1, 0, 0 }, c { 0, 1, 0 };
    auto hit = fra::Raycast({ { 0.2f, 0.2f, 3 }, { 0, 0, -1 } }, a, b, c);
    ASSERT_TRUE(hit);
    EXPECT_NEAR(*hit, 3.0f, kEps);
    EXPECT_TRUE(fra::Raycast({ { 0.2f, 0.2f, -3 }, { 0, 0, 1 } }, a, b, c));
    EXPECT_FALSE(fra::Raycast({ { 0.9f, 0.9f, 3 }, { 0, 0, -1 } }, a, b, c));
    EXPECT_FALSE(fra::Raycast({ { 0.2f, 0.2f, 3 }, { 1, 0, 0 } }, a, b, c));
}

namespace
{
    fra::Mat4 TestVP(float zNear, float zFar)
    {
        const fra::Mat4 view =
            fra::LookAt({ 0, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 });
        return fra::Perspective(fra::Radians(90.0f), 1.0f, zNear, zFar) * view;
    }
} // namespace

TEST(Geometry, FrustumCullsSpheresAndBoxes)
{
    for (const bool reverse : { false, true })
    {
        const auto f = fra::Frustum::FromViewProjection(
            reverse ? TestVP(100.0f, 0.1f) : TestVP(0.1f, 100.0f));
        EXPECT_TRUE(fra::Overlaps(f, fra::Sphere { { 0, 0, -10 }, 1 }));
        EXPECT_FALSE(fra::Overlaps(f, fra::Sphere { { 0, 0, 10 }, 1 }));
        EXPECT_FALSE(fra::Overlaps(f, fra::Sphere { { 0, 0, -200 }, 1 }));
        EXPECT_FALSE(fra::Overlaps(f, fra::Sphere { { 50, 0, -10 }, 1 }));
        EXPECT_TRUE(
            fra::Overlaps(f, fra::Aabb { { -1, -1, -11 }, { 1, 1, -9 } }));
        EXPECT_FALSE(
            fra::Overlaps(f, fra::Aabb { { 40, -1, -11 }, { 42, 1, -9 } }));
        EXPECT_FALSE(
            fra::Overlaps(f, fra::Aabb { { -1, -1, 5 }, { 1, 1, 7 } }));
    }
}

TEST(Geometry, ScreenRayThroughCenterAndCorner)
{
    for (const bool reverse : { false, true })
    {
        const fra::Mat4 vp =
            reverse ? TestVP(100.0f, 0.1f) : TestVP(0.1f, 100.0f);
        const fra::Mat4 inv = fra::Inverse(vp);

        const fra::Ray center = fra::ScreenRay({ 0, 0 }, inv, reverse);
        ExpectNear(center.direction, { 0, 0, -1 });
        EXPECT_NEAR(center.origin.z, -0.1f, 1e-3f);

        // 90 degree fov, aspect 1: the +1,+1 corner is at 45 degrees.
        const fra::Ray corner = fra::ScreenRay({ 1, 1 }, inv, reverse);
        ExpectNear(corner.direction, fra::Normalize(fra::Vec3 { 1, 1, -1 }));
    }
}
