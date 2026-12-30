#include "Freya/Asset/FoliageAnalysis.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace
{
    struct Mesh
    {
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
    };

    fra::Vertex V(float x, float y, float z)
    {
        fra::Vertex v {};
        v.position = fra::Vec3(x, y, z);
        return v;
    }

    /// Four corners in order, two triangles (0,1,2) and (0,2,3).
    Mesh Quad(const std::array<fra::Vec3, 4>& c, bool flip = false)
    {
        Mesh m;
        for (const auto& p : c)
            m.vertices.push_back(V(p.x, p.y, p.z));
        if (flip)
            m.indices = { 0, 2, 1, 0, 3, 2 };
        else
            m.indices = { 0, 1, 2, 0, 2, 3 };
        return m;
    }

    /// Appends `src` to `dst`, shifting its indices.
    void Append(Mesh& dst, const Mesh& src)
    {
        const auto base = static_cast<std::uint32_t>(dst.vertices.size());
        dst.vertices.insert(dst.vertices.end(), src.vertices.begin(),
                            src.vertices.end());
        for (const auto i : src.indices)
            dst.indices.push_back(base + i);
    }

    /// Open tube around the Y axis, `sides` segments, from y0 to y1.
    Mesh Tube(int sides, float y0, float y1, float radius)
    {
        Mesh m;
        for (int row = 0; row < 2; ++row)
        {
            const float y = row == 0 ? y0 : y1;
            for (int s = 0; s < sides; ++s)
            {
                const float a = 2.0f * std::numbers::pi_v<float> * s / sides;
                m.vertices.push_back(
                    V(radius * std::cos(a), y, radius * std::sin(a)));
            }
        }
        const auto n = static_cast<std::uint32_t>(sides);
        for (std::uint32_t s = 0; s < n; ++s)
        {
            const auto t = (s + 1) % n;
            m.indices.insert(m.indices.end(), { s, t, n + t, s, n + t, n + s });
        }
        return m;
    }

    Mesh Cube()
    {
        Mesh m;
        for (int i = 0; i < 8; ++i)
        {
            m.vertices.push_back(V(i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f,
                                   i & 4 ? 0.5f : -0.5f));
        }
        // Quads of the six faces, as pairs of triangles.
        const std::uint32_t quads[6][4] = {
            { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 },
            { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 },
        };
        for (const auto& q : quads)
        {
            m.indices.insert(m.indices.end(),
                             { q[0], q[1], q[2], q[0], q[2], q[3] });
        }
        return m;
    }

    Mesh UvSphere(int segments, int rings, float radius)
    {
        Mesh m;
        m.vertices.push_back(V(0.f, radius, 0.f)); // top pole
        for (int r = 1; r < rings; ++r)
        {
            const float lat = std::numbers::pi_v<float> * r / rings;
            for (int s = 0; s < segments; ++s)
            {
                const float lon =
                    2.0f * std::numbers::pi_v<float> * s / segments;
                m.vertices.push_back(V(radius * std::sin(lat) * std::cos(lon),
                                       radius * std::cos(lat),
                                       radius * std::sin(lat) * std::sin(lon)));
            }
        }
        m.vertices.push_back(V(0.f, -radius, 0.f)); // bottom pole

        const auto S      = static_cast<std::uint32_t>(segments);
        const auto top    = 0u;
        const auto bottom = static_cast<std::uint32_t>(m.vertices.size() - 1);
        auto       ring   = [S](std::uint32_t r, std::uint32_t s) {
            return 1 + (r - 1) * S + (s % S);
        };
        const auto R = static_cast<std::uint32_t>(rings);
        for (std::uint32_t s = 0; s < S; ++s)
            m.indices.insert(m.indices.end(),
                             { top, ring(1, s), ring(1, s + 1) });
        for (std::uint32_t r = 1; r + 1 < R; ++r)
        {
            for (std::uint32_t s = 0; s < S; ++s)
            {
                m.indices.insert(
                    m.indices.end(),
                    { ring(r, s), ring(r + 1, s), ring(r + 1, s + 1),
                      ring(r, s), ring(r + 1, s + 1), ring(r, s + 1) });
            }
        }
        for (std::uint32_t s = 0; s < S; ++s)
        {
            m.indices.insert(m.indices.end(),
                             { bottom, ring(R - 1, s + 1), ring(R - 1, s) });
        }
        return m;
    }

    /// Strip of two quads (four triangles) on the XY plane, base on y = 0.
    /// The second quad is bent by `bendDeg` from the first.
    Mesh Ribbon(float bendDeg)
    {
        const float     rad = bendDeg * std::numbers::pi_v<float> / 180.f;
        const fra::Vec3 c0(0.f, 0.f, 0.f);
        const fra::Vec3 c1(0.f, 0.5f, 0.f);
        const fra::Vec3 c2(c1.x + 0.5f * std::sin(rad),
                           c1.y + 0.5f * std::cos(rad), 0.f);
        Mesh            m;
        for (const auto& c : { c0, c1, c2 })
        {
            m.vertices.push_back(V(c.x, c.y, -0.1f));
            m.vertices.push_back(V(c.x, c.y, 0.1f));
        }
        m.indices = { 0, 2, 3, 0, 3, 1, 2, 4, 5, 2, 5, 3 };
        return m;
    }

    /// Moves every vertex by (dx, dy, dz) and returns the mesh.
    Mesh Moved(Mesh m, float dx, float dy, float dz)
    {
        for (auto& v : m.vertices)
            v.position = fra::Vec3(
                v.position.x + dx, v.position.y + dy, v.position.z + dz);
        return m;
    }

    fra::FoliageStats Analyze(Mesh& m)
    {
        return fra::AnalyzeFoliage(m.vertices, m.indices);
    }

    std::array<fra::Vec3, 4> FlatSquare(float y, float size = 1.f)
    {
        const float h = 0.5f * size;
        return { fra::Vec3(-h, y, -h), fra::Vec3(h, y, -h), fra::Vec3(h, y, h),
                 fra::Vec3(-h, y, h) };
    }

    void ExpectSolidWeights(const Mesh& m)
    {
        for (const auto& v : m.vertices)
        {
            EXPECT_FLOAT_EQ(v.weights.y, 0.f);
            EXPECT_FLOAT_EQ(v.weights.z, 0.f);
            EXPECT_FLOAT_EQ(v.weights.w, fra::kFoliageAnalysed);
        }
    }
} // namespace

TEST(FoliageAnalysisSpec, RaisedQuadIsOneCard)
{
    auto m = Quad({ fra::Vec3(-0.5f, 2.f, -0.5f), fra::Vec3(0.5f, 2.f, -0.5f),
                    fra::Vec3(0.5f, 2.f, 0.5f), fra::Vec3(-0.5f, 2.f, 0.5f) });
    const auto s = Analyze(m);

    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.blades, 0u);
    EXPECT_EQ(s.solid, 0u);
    EXPECT_TRUE(s.HasLeaves());

    const float phase = m.vertices[0].weights.z;
    EXPECT_GE(phase, 0.f);
    EXPECT_LT(phase, 1.f);
    for (const auto& v : m.vertices)
    {
        EXPECT_FLOAT_EQ(v.weights.x, 1.f); // x untouched
        EXPECT_FLOAT_EQ(v.weights.w, fra::kFoliageAnalysed);
        EXPECT_FLOAT_EQ(v.weights.z, phase);
        // Corners are the farthest points from the centroid: weight 1.
        EXPECT_NEAR(v.weights.y, 1.f, 1e-5f);
    }
}

TEST(FoliageAnalysisSpec, TiltedAndReversedQuadIsStillACard)
{
    // Rotated about X by 0.7 rad, then lifted; winding reversed.
    const float              a = 0.7f;
    std::array<fra::Vec3, 4> c = FlatSquare(0.f);
    for (auto& p : c)
    {
        const float y = p.y * std::cos(a) - p.z * std::sin(a);
        const float z = p.y * std::sin(a) + p.z * std::cos(a);
        p             = fra::Vec3(p.x, y + 3.f, z);
    }
    auto       m = Quad(c, true);
    const auto s = Analyze(m);

    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.solid, 0u);
    for (const auto& v : m.vertices)
        EXPECT_GE(v.weights.y, 0.7f - 1e-5f);
}

TEST(FoliageAnalysisSpec, DoubleSidedQuadSharingIndicesIsOneCard)
{
    Mesh m = Quad({ fra::Vec3(-0.5f, 2.f, -0.5f), fra::Vec3(0.5f, 2.f, -0.5f),
                    fra::Vec3(0.5f, 2.f, 0.5f), fra::Vec3(-0.5f, 2.f, 0.5f) });
    // Back face: same corners, opposite winding.
    m.indices.insert(m.indices.end(), { 0, 2, 1, 0, 3, 2 });

    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.solid, 0u);
}

TEST(FoliageAnalysisSpec, DoubleSidedQuadWithDuplicatedVerticesIsOneCard)
{
    Mesh front =
        Quad({ fra::Vec3(-0.5f, 2.f, -0.5f), fra::Vec3(0.5f, 2.f, -0.5f),
               fra::Vec3(0.5f, 2.f, 0.5f), fra::Vec3(-0.5f, 2.f, 0.5f) });
    Mesh back =
        Quad({ fra::Vec3(-0.5f, 2.f, -0.5f), fra::Vec3(0.5f, 2.f, -0.5f),
               fra::Vec3(0.5f, 2.f, 0.5f), fra::Vec3(-0.5f, 2.f, 0.5f) },
             true);
    Append(front, back);

    const auto s = Analyze(front);
    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.solid, 0u);
}

TEST(FoliageAnalysisSpec, UvSeamDuplicatesAreWeldedIntoOneCard)
{
    // Each corner is repeated per triangle, as after a UV split.
    Mesh                           m;
    const std::array<fra::Vec3, 4> c = FlatSquare(2.f);
    m.vertices                       = {
        V(c[0].x, c[0].y, c[0].z), V(c[1].x, c[1].y, c[1].z),
        V(c[2].x, c[2].y, c[2].z), V(c[0].x, c[0].y, c[0].z),
        V(c[2].x, c[2].y, c[2].z), V(c[3].x, c[3].y, c[3].z),
    };
    m.indices = { 0, 1, 2, 3, 4, 5 };

    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.solid, 0u);
}

TEST(FoliageAnalysisSpec, OpenFourSidedTubeIsNotACard)
{
    Mesh raised = Tube(4, 1.f, 3.f, 0.1f);
    Mesh ground = Tube(4, 0.f, 2.f, 0.1f);

    const auto sRaised = Analyze(raised);
    EXPECT_EQ(sRaised.cards, 0u);
    EXPECT_EQ(sRaised.blades, 0u);
    EXPECT_EQ(sRaised.solid, 1u);
    ExpectSolidWeights(raised);

    const auto sGround = Analyze(ground);
    EXPECT_EQ(sGround.cards, 0u);
    EXPECT_EQ(sGround.blades, 0u);
    EXPECT_EQ(sGround.solid, 1u);
    ExpectSolidWeights(ground);
}

TEST(FoliageAnalysisSpec, OpenEightSidedTubeIsNotACard)
{
    Mesh raised = Tube(8, 1.f, 3.f, 0.1f);
    Mesh ground = Tube(8, 0.f, 2.f, 0.1f);

    const auto sRaised = Analyze(raised);
    EXPECT_EQ(sRaised.cards, 0u);
    EXPECT_EQ(sRaised.blades, 0u);
    EXPECT_EQ(sRaised.solid, 1u);
    ExpectSolidWeights(raised);

    const auto sGround = Analyze(ground);
    EXPECT_EQ(sGround.cards, 0u);
    EXPECT_EQ(sGround.blades, 0u);
    EXPECT_EQ(sGround.solid, 1u);
    ExpectSolidWeights(ground);
}

TEST(FoliageAnalysisSpec, ClosedCubeIsSolid)
{
    Mesh       m = Cube();
    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 0u);
    EXPECT_EQ(s.blades, 0u);
    EXPECT_EQ(s.solid, 1u);
    EXPECT_FALSE(s.HasLeaves());
    ExpectSolidWeights(m);
}

TEST(FoliageAnalysisSpec, ClosedSphereIsSolid)
{
    Mesh       m = UvSphere(12, 8, 0.5f);
    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 0u);
    EXPECT_EQ(s.blades, 0u);
    EXPECT_EQ(s.solid, 1u);
    ExpectSolidWeights(m);
}

TEST(FoliageAnalysisSpec, BentRibbonOnGroundIsABladeRootedAtZero)
{
    Mesh       m = Ribbon(60.f); // λ1 = 0.75: thin, but bent
    const auto s = Analyze(m);

    EXPECT_EQ(s.cards, 0u);
    EXPECT_EQ(s.blades, 1u);
    EXPECT_EQ(s.solid, 0u);

    // Base (y = 0) at weight 0, tip (highest row) at weight 1.
    const float phase = m.vertices[0].weights.z;
    for (std::size_t i = 0; i < 6; ++i)
        EXPECT_FLOAT_EQ(m.vertices[i].weights.z, phase);
    EXPECT_FLOAT_EQ(m.vertices[0].weights.y, 0.f);
    EXPECT_FLOAT_EQ(m.vertices[1].weights.y, 0.f);
    EXPECT_NEAR(m.vertices[2].weights.y, 0.5f / 0.75f, 1e-4f);
    EXPECT_NEAR(m.vertices[4].weights.y, 1.f, 1e-5f);
    EXPECT_NEAR(m.vertices[5].weights.y, 1.f, 1e-5f);
    for (const auto& v : m.vertices)
        EXPECT_FLOAT_EQ(v.weights.w, fra::kFoliageAnalysed);
}

TEST(FoliageAnalysisSpec, NearlyFlatGrassBladeOnGroundIsABlade)
{
    // λ1 = 0.98: flat enough to match the card rule, but rooted on y = 0.
    Mesh       m = Ribbon(15.f);
    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 0u);
    EXPECT_EQ(s.blades, 1u);
    EXPECT_FLOAT_EQ(m.vertices[0].weights.y, 0.f);
    EXPECT_NEAR(m.vertices[4].weights.y, 1.f, 1e-5f);
}

TEST(FoliageAnalysisSpec, NearlyFlatRibbonRaisedOffGroundIsACard)
{
    // Same piece lifted off y = 0: not rooted, so a card.
    Mesh       m = Moved(Ribbon(15.f), 0.f, 2.f, 0.f);
    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.blades, 0u);
    EXPECT_EQ(s.solid, 0u);
}

TEST(FoliageAnalysisSpec, RibbonBentNinetyDegreesIsSolid)
{
    // λ1 = 0.5 is below the blade threshold: too sharp to be a blade.
    Mesh       m = Ribbon(90.f);
    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 0u);
    EXPECT_EQ(s.blades, 0u);
    EXPECT_EQ(s.solid, 1u);
    ExpectSolidWeights(m);
}

TEST(FoliageAnalysisSpec, CardAndSolidInOneMeshAreClassifiedSeparately)
{
    Mesh m = Cube();
    Mesh card =
        Quad({ fra::Vec3(-0.5f, 3.f, -0.5f), fra::Vec3(0.5f, 3.f, -0.5f),
               fra::Vec3(0.5f, 3.f, 0.5f), fra::Vec3(-0.5f, 3.f, 0.5f) });
    Append(m, card);

    const auto s = Analyze(m);
    EXPECT_EQ(s.cards, 1u);
    EXPECT_EQ(s.solid, 1u);

    for (std::size_t i = 0; i < 8; ++i)
        EXPECT_FLOAT_EQ(m.vertices[i].weights.y, 0.f); // cube
    for (std::size_t i = 8; i < 12; ++i)
        EXPECT_GE(m.vertices[i].weights.y, 0.7f - 1e-5f); // card
}

TEST(FoliageAnalysisSpec, EachCardHasItsOwnPhase)
{
    Mesh a = Quad(FlatSquare(2.f));
    Mesh b = Moved(Quad(FlatSquare(2.f)), 3.f, 0.f, 0.f);
    Append(a, b);

    const auto s = Analyze(a);
    EXPECT_EQ(s.cards, 2u);

    const float pa = a.vertices[0].weights.z;
    const float pb = a.vertices[4].weights.z;
    EXPECT_GE(pa, 0.f);
    EXPECT_LT(pa, 1.f);
    EXPECT_GE(pb, 0.f);
    EXPECT_LT(pb, 1.f);
    EXPECT_NE(pa, pb);
}

TEST(FoliageAnalysisSpec, ModelWithoutLeavesIsMarkedStatic)
{
    Mesh       m = Cube();
    const auto s = Analyze(m);
    ASSERT_FALSE(s.HasLeaves());

    fra::MarkFoliageStatic(m.vertices);
    for (const auto& v : m.vertices)
    {
        EXPECT_FLOAT_EQ(v.weights.x, 1.f);
        EXPECT_FLOAT_EQ(v.weights.y, 0.f);
        EXPECT_FLOAT_EQ(v.weights.z, 0.f);
        EXPECT_FLOAT_EQ(v.weights.w, fra::kFoliageStatic);
    }
}

TEST(FoliageAnalysisSpec, EmptyInputGivesEmptyStats)
{
    std::vector<fra::Vertex>   vertices;
    std::vector<std::uint32_t> indices;
    const auto                 s = fra::AnalyzeFoliage(vertices, indices);
    EXPECT_FALSE(s.HasLeaves());
    EXPECT_EQ(s.cards, 0u);
    EXPECT_EQ(s.blades, 0u);
    EXPECT_EQ(s.solid, 0u);
}
