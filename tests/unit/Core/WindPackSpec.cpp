#include <Freya/Core/Atmosphere.hpp>

#include <gtest/gtest.h>

#include <cstdint>

namespace
{
    using fra::SceneInstanceFlags;

    constexpr auto kLow = static_cast<SceneInstanceFlags>(0xABu);

    std::uint32_t Bits(SceneInstanceFlags flags)
    {
        return static_cast<std::uint32_t>(flags);
    }
} // namespace

TEST(WindPackSpec, ZeroWeightKeepsFlagsWithoutWindBits)
{
    const auto packed = fra::PackWind(kLow, 0.0f, 1.5f);
    EXPECT_EQ(Bits(packed), 0xABu);
}

TEST(WindPackSpec, FullWeightSetsByteEight)
{
    const auto packed = fra::PackWind(kLow, 1.0f);
    EXPECT_EQ((Bits(packed) >> 8u) & 0xFFu, 255u);
    EXPECT_EQ(Bits(packed) & 0xFFu, 0xABu);
}

TEST(WindPackSpec, HalfWeightRoundsToNearest)
{
    // 0.5 * 255 = 127.5, rounded up to 128.
    const auto packed = fra::PackWind(kLow, 0.5f);
    EXPECT_EQ((Bits(packed) >> 8u) & 0xFFu, 128u);
}

TEST(WindPackSpec, WeightIsClamped)
{
    EXPECT_EQ((Bits(fra::PackWind(kLow, 3.0f)) >> 8u) & 0xFFu, 255u);
    EXPECT_EQ(Bits(fra::PackWind(kLow, -1.0f)) >> 8u, 0u);
}

TEST(WindPackSpec, PivotHeightIsStoredInCentimetres)
{
    const auto packed = fra::PackWind(kLow, 1.0f, 0.35f);
    EXPECT_EQ(Bits(packed) >> 16u, 35u);
}

TEST(WindPackSpec, PivotHeightIsClampedToSixteenBits)
{
    EXPECT_EQ(Bits(fra::PackWind(kLow, 1.0f, -2.0f)) >> 16u, 0u);
    EXPECT_EQ(Bits(fra::PackWind(kLow, 1.0f, 1000.0f)) >> 16u, 65535u);
}

TEST(WindPackSpec, LowByteOfFlagsIsPreserved)
{
    const auto packed = fra::PackWind(kLow, 0.25f, 2.0f);
    EXPECT_EQ(Bits(packed) & 0xFFu, 0xABu);
}
