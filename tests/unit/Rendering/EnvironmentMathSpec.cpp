#include <gtest/gtest.h>

#include "Freya/Core/Lighting/EnvironmentMath.hpp"

#include <numbers>
#include <vector>

TEST(EnvironmentMath, AUniformSkyOfRadianceOneLightsWithPi)
{
    std::vector<float> map(64 * 32 * 4, 1.0f);
    const auto         levels = fra::MeasureEnvironment(map, 64, 32);
    EXPECT_NEAR(levels.illuminance, std::numbers::pi_v<float>, 0.01f);
    EXPECT_NEAR(levels.meanLuminance, 1.0f, 1e-4f);
    EXPECT_FLOAT_EQ(levels.peakLuminance, 1.0f);
}

TEST(EnvironmentMath, TheGroundDoesNotLightASurfaceFacingUp)
{
    std::vector<float> map(64 * 32 * 4, 0.0f);
    std::fill(map.begin() + map.size() / 2, map.end(), 5.0f);
    EXPECT_FLOAT_EQ(fra::MeasureEnvironment(map, 64, 32).illuminance, 0.0f);
}
