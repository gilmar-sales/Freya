#pragma once

#include "Freya/Config.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace FREYA_NAMESPACE
{
    /// What an equirectangular RGBA radiance map (row 0 = +Y) sends to a
    /// surface facing up.
    struct EnvironmentLevels
    {
        /// Upper hemisphere illuminance, from Rec.709 luminance. pi for a
        /// uniform sky of radiance 1.
        float illuminance   = 0.0f;
        float meanLuminance = 0.0f;
        float peakLuminance = 0.0f;
    };

    inline EnvironmentLevels MeasureEnvironment(
        std::span<const float> rgba, const int width, const int height)
    {
        constexpr double  pi = std::numbers::pi;
        EnvironmentLevels levels;
        double            illuminance = 0.0, total = 0.0, solidAngle = 0.0;
        for (int y = 0; y < height; ++y)
        {
            const double theta = pi * (y + 0.5) / height;
            const double texel =
                (2.0 * pi / width) * (pi / height) * std::sin(theta);
            const double up = std::max(std::cos(theta), 0.0);
            for (int x = 0; x < width; ++x)
            {
                const auto  i = (static_cast<std::size_t>(y) * width + x) * 4;
                const float luminance =
                    0.2126f * rgba[i] + 0.7152f * rgba[i + 1] +
                    0.0722f * rgba[i + 2];
                illuminance += luminance * up * texel;
                total += luminance * texel;
                solidAngle += texel;
                levels.peakLuminance =
                    std::max(levels.peakLuminance, luminance);
            }
        }
        levels.illuminance   = static_cast<float>(illuminance);
        levels.meanLuminance = static_cast<float>(total / solidAngle);
        return levels;
    }
} // namespace FREYA_NAMESPACE
