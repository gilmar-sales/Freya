#include <Freya/Internal/ExpandRgbToRgba.hpp>

#include <gtest/gtest.h>

#include <array>

TEST(ExpandRgbToRgba, KeepsColorAndAddsOpaqueAlpha)
{
    constexpr std::array<std::uint8_t, 6> rgb { 1, 2, 3, 4, 5, 6 };

    const auto rgba = fra::detail::ExpandRgbToRgba(rgb);

    EXPECT_EQ(rgba, (std::vector<std::uint8_t> { 1, 2, 3, 255, 4, 5, 6, 255 }));
}
