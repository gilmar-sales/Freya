#include "Freya/Internal/TangentSigns.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace
{
    // Unit square facing +Z, UVs following x and y, optionally mirrored.
    std::vector<fra::Vertex> Square(const bool mirrorU, const bool mirrorV)
    {
        std::vector<fra::Vertex> vertices(4);
        const float corners[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        for (int i = 0; i < 4; ++i)
        {
            const float x        = corners[i][0];
            const float y        = corners[i][1];
            vertices[i].position = { x, y, 0.0f };
            vertices[i].normal   = { 0.0f, 0.0f, 1.0f };
            vertices[i].texCoord = { mirrorU ? 1.0f - x : x,
                                     mirrorV ? 1.0f - y : y };
        }
        return vertices;
    }

    float SignOf(std::vector<fra::Vertex>          vertices,
                 const std::vector<std::uint32_t>& indices)
    {
        fra::ComputeTangentSigns(vertices, indices);
        for (const auto& vertex : vertices)
            EXPECT_EQ(vertex.tangentSign, vertices[0].tangentSign);
        return vertices[0].tangentSign;
    }

    const std::vector<std::uint32_t> kFront = { 0, 1, 2, 0, 2, 3 };
} // namespace

TEST(TangentSign, FollowsTheUvOrientation)
{
    EXPECT_EQ(SignOf(Square(false, false), kFront), 1.0f);
    EXPECT_EQ(SignOf(Square(true, false), kFront), -1.0f);
    EXPECT_EQ(SignOf(Square(false, true), kFront), -1.0f);
    EXPECT_EQ(SignOf(Square(true, true), kFront), 1.0f);
}

// The sign belongs to the normal and the UVs, not to the index order.
TEST(TangentSign, IgnoresTheWindingOrder)
{
    const std::vector<std::uint32_t> back = { 0, 2, 1, 0, 3, 2 };
    EXPECT_EQ(SignOf(Square(false, false), back), 1.0f);
    EXPECT_EQ(SignOf(Square(true, false), back), -1.0f);
}
