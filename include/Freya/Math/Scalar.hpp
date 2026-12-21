#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Constants.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace FREYA_NAMESPACE
{
    [[nodiscard]] constexpr float Radians(float degrees) noexcept
    {
        return degrees * (Pi / 180.0f);
    }

    [[nodiscard]] constexpr float Degrees(float radians) noexcept
    {
        return radians * (180.0f / Pi);
    }

    template <typename T>
        requires std::is_arithmetic_v<T>
    [[nodiscard]] constexpr T Min(T a, T b) noexcept
    {
        return std::min(a, b);
    }

    template <typename T>
        requires std::is_arithmetic_v<T>
    [[nodiscard]] constexpr T Max(T a, T b) noexcept
    {
        return std::max(a, b);
    }

    template <typename T>
    [[nodiscard]] constexpr T Clamp(T v, T lo, T hi) noexcept
    {
        return std::min(std::max(v, lo), hi);
    }

    template <typename T>
    [[nodiscard]] constexpr T Mix(T a, T b, float t) noexcept
    {
        return a + (b - a) * t;
    }

} // namespace FREYA_NAMESPACE
