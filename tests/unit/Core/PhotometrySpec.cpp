#include <gtest/gtest.h>

#include <Freya/Core/Photometry.hpp>

#include <numbers>

TEST(Photometry, SunnySixteenIsAboutEv15)
{
    EXPECT_NEAR(fra::Ev100FromCamera(16.0f, 1.0f / 100.0f, 100.0f),
                std::log2(25600.0f), 1e-5f);
    EXPECT_NEAR(fra::Ev100FromCamera(16.0f, 1.0f / 125.0f, 100.0f), 14.97f,
                0.01f);
}

TEST(Photometry, ExposureSaturatesAtTheLuminanceOfItsEv)
{
    EXPECT_NEAR(1.0f / fra::ExposureFromEv100(15.0f), 39321.6f, 0.1f);
    EXPECT_FLOAT_EQ(fra::ExposureFromEv100(8.0f),
                    2.0f * fra::ExposureFromEv100(9.0f));
}

TEST(Photometry, Lumens)
{
    constexpr float pi = std::numbers::pi_v<float>;
    EXPECT_FLOAT_EQ(fra::LumensToCandela(4.0f * pi), 1.0f);
    EXPECT_FLOAT_EQ(fra::SpotLumensToCandela(pi), 1.0f);
    // A 2 m x 1 m panel.
    EXPECT_FLOAT_EQ(fra::AreaLumensToNits(2.0f * pi, 1.0f, 0.5f), 1.0f);
}
