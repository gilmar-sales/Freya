#include <Freya/Asset/Impostor.hpp>
#include <Freya/Asset/ImpostorProcessing.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
    using fra::ImpostorMode;

    std::vector<fra::Vec3> Directions(const bool upperOnly)
    {
        std::vector<fra::Vec3> out;
        for (int x = -3; x <= 3; ++x)
            for (int y = upperOnly ? 0 : -3; y <= 3; ++y)
                for (int z = -3; z <= 3; ++z)
                    if (x != 0 || y != 0 || z != 0)
                        out.push_back(fra::Normalize(fra::Vec3(
                            static_cast<float>(x), static_cast<float>(y),
                            static_cast<float>(z))));
        return out;
    }

    void ExpectRoundTrip(const ImpostorMode mode, const bool upperOnly)
    {
        for (const auto& d : Directions(upperOnly))
        {
            const auto uv = fra::ImpostorEncodeDirection(d, mode);
            EXPECT_GE(uv.x, 0.0f);
            EXPECT_LE(uv.x, 1.0f);
            EXPECT_GE(uv.y, 0.0f);
            EXPECT_LE(uv.y, 1.0f);
            const auto back = fra::ImpostorDecodeDirection(uv, mode);
            EXPECT_NEAR(fra::Dot(d, back), 1.0f, 1e-5f)
                << d.x << ' ' << d.y << ' ' << d.z;
        }
    }

    /// Uniform supersampled maps with a covered rectangle per frame.
    struct Source
    {
        std::vector<std::uint8_t> albedo, normalDepth, material;
        std::uint32_t             size;

        explicit Source(const std::uint32_t side) :
            albedo(side * side * 4, 0), normalDepth(side * side * 4, 0),
            material(side * side * 4, 0), size(side)
        {
        }

        void Cover(const std::uint32_t x0, const std::uint32_t y0,
                   const std::uint32_t x1, const std::uint32_t y1,
                   const std::uint8_t red)
        {
            for (auto y = y0; y < y1; ++y)
            {
                for (auto x = x0; x < x1; ++x)
                {
                    const auto at       = (y * size + x) * 4;
                    albedo[at]          = red;
                    albedo[at + 3]      = 255;
                    normalDepth[at]     = 128;
                    normalDepth[at + 1] = 255;
                    normalDepth[at + 2] = 128;
                    normalDepth[at + 3] = 64;
                    material[at]        = 200;
                }
            }
        }

        [[nodiscard]] fra::ImpostorPixels Process(
            const std::uint32_t grid, const std::uint32_t frame,
            const std::uint32_t supersample) const
        {
            return fra::ProcessImpostorAtlas(
                albedo, normalDepth, material, grid, frame, supersample);
        }
    };
} // namespace

TEST(Impostor, SphereModeRoundTrips)
{
    ExpectRoundTrip(ImpostorMode::Sphere, false);
}

TEST(Impostor, HemisphereModeRoundTrips)
{
    ExpectRoundTrip(ImpostorMode::Hemisphere, true);
}

TEST(Impostor, HemisphereClampsDirectionsBelowTheHorizon)
{
    const auto uv = fra::ImpostorEncodeDirection(
        fra::Normalize(fra::Vec3(1.0f, -1.0f, 0.0f)), ImpostorMode::Hemisphere);
    const auto d = fra::ImpostorDecodeDirection(uv, ImpostorMode::Hemisphere);
    EXPECT_NEAR(d.x, 1.0f, 1e-5f);
    EXPECT_NEAR(d.y, 0.0f, 1e-5f);
}

TEST(Impostor, CentreFrameOfAnOddGridLooksFromAbove)
{
    for (const auto mode : { ImpostorMode::Hemisphere, ImpostorMode::Sphere })
    {
        const auto d = fra::ImpostorFrameDirection(2, 2, 5, mode);
        EXPECT_NEAR(d.y, 1.0f, 1e-5f);
    }
}

TEST(Impostor, FrameBasisIsOrthonormalIncludingThePoles)
{
    auto directions = Directions(false);
    directions.push_back(fra::Vec3(0.0f, 1.0f, 0.0f));
    directions.push_back(fra::Vec3(0.0f, -1.0f, 0.0f));
    for (const auto& d : directions)
    {
        const auto basis = fra::ImpostorFrameBasis(d);
        EXPECT_NEAR(fra::Length(basis.right), 1.0f, 1e-5f);
        EXPECT_NEAR(fra::Length(basis.up), 1.0f, 1e-5f);
        EXPECT_NEAR(fra::Dot(basis.right, basis.up), 0.0f, 1e-5f);
        EXPECT_NEAR(fra::Dot(basis.right, d), 0.0f, 1e-5f);
        EXPECT_NEAR(fra::Dot(basis.up, d), 0.0f, 1e-5f);
    }
}

TEST(ImpostorProcessing, MipsStopAtFourTexelFrames)
{
    EXPECT_EQ(fra::ImpostorMipCount(8), 2u);
    EXPECT_EQ(fra::ImpostorMipCount(64), 5u);
}

TEST(ImpostorProcessing, ResolvesSamplesIntoCoverage)
{
    // One 8x8 frame at 2x: cover one of the four samples of texel (0, 0).
    Source source(16);
    source.Cover(0, 0, 1, 1, 255);
    const auto out = source.Process(1, 8, 2);
    EXPECT_EQ(out.albedo[0][0], 255);
    EXPECT_EQ(out.albedo[0][3], 64);
    EXPECT_EQ(out.normalDepth[0][3], 64);
    EXPECT_EQ(out.material[0][0], 200);
}

TEST(ImpostorProcessing, DilatesInsideTheFrameOnly)
{
    // Two 8x8 frames per side; only the first has content.
    Source source(16);
    source.Cover(3, 3, 5, 5, 255);
    const auto out = source.Process(2, 8, 1);

    for (std::uint32_t level = 0; level < 2; ++level)
    {
        const auto side  = 16u >> level;
        const auto frame = 8u >> level;
        for (std::uint32_t y = 0; y < side; ++y)
        {
            for (std::uint32_t x = 0; x < side; ++x)
            {
                const auto at    = (y * side + x) * 4;
                const bool first = x < frame && y < frame;
                EXPECT_EQ(out.albedo[level][at], first ? 255 : 0)
                    << level << ':' << x << ',' << y;
                if (!first)
                    EXPECT_EQ(out.albedo[level][at + 3], 0);
            }
        }
    }
    // Dilation fills colour, never coverage.
    EXPECT_EQ(out.albedo[0][3], 0);
    EXPECT_EQ(out.normalDepth[0][1], 255);
}

TEST(ImpostorProcessing, KeepsAlphaTestCoverageInMips)
{
    // 1-texel stripes covering 1/4 of a 16x16 frame would average to alpha
    // 0.25 and vanish from the alpha test without coverage preservation.
    Source source(16);
    for (std::uint32_t x = 0; x < 16; x += 4)
        source.Cover(x, 0, x + 1, 16, 255);
    const auto out = source.Process(1, 16, 1);

    int passed = 0;
    for (std::size_t i = 3; i < out.albedo[1].size(); i += 4)
        passed += out.albedo[1][i] >= fra::kImpostorAlphaCutoff ? 1 : 0;
    EXPECT_GT(passed, 0);
}
