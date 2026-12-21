#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Scalar.hpp"

#include <cstddef>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    template <typename T>
    struct TVec2
    {
        T x {};
        T y {};

        constexpr TVec2() noexcept = default;
        constexpr explicit TVec2(T s) noexcept : x(s), y(s) {}
        constexpr TVec2(T x, T y) noexcept : x(x), y(y) {}

        [[nodiscard]] constexpr T& operator[](std::size_t i) noexcept
        {
            return i == 0 ? x : y;
        }
        [[nodiscard]] constexpr const T& operator[](
            std::size_t i) const noexcept
        {
            return i == 0 ? x : y;
        }

        [[nodiscard]] friend constexpr bool operator==(
            const TVec2&, const TVec2&) noexcept = default;

        constexpr TVec2& operator+=(const TVec2& o) noexcept
        {
            x += o.x;
            y += o.y;
            return *this;
        }
        constexpr TVec2& operator-=(const TVec2& o) noexcept
        {
            x -= o.x;
            y -= o.y;
            return *this;
        }
        constexpr TVec2& operator*=(const TVec2& o) noexcept
        {
            x *= o.x;
            y *= o.y;
            return *this;
        }
        constexpr TVec2& operator*=(T s) noexcept
        {
            x *= s;
            y *= s;
            return *this;
        }
        constexpr TVec2& operator/=(T s) noexcept
        {
            x /= s;
            y /= s;
            return *this;
        }

        [[nodiscard]] friend constexpr TVec2 operator+(TVec2        a,
                                                       const TVec2& b) noexcept
        {
            return a += b;
        }
        [[nodiscard]] friend constexpr TVec2 operator-(TVec2        a,
                                                       const TVec2& b) noexcept
        {
            return a -= b;
        }
        [[nodiscard]] friend constexpr TVec2 operator*(TVec2        a,
                                                       const TVec2& b) noexcept
        {
            return a *= b;
        }
        [[nodiscard]] friend constexpr TVec2 operator*(TVec2 a, T s) noexcept
        {
            return a *= s;
        }
        [[nodiscard]] friend constexpr TVec2 operator*(T s, TVec2 a) noexcept
        {
            return a *= s;
        }
        [[nodiscard]] friend constexpr TVec2 operator/(TVec2 a, T s) noexcept
        {
            return a /= s;
        }
        [[nodiscard]] friend constexpr TVec2 operator-(const TVec2& a) noexcept
        {
            return { -a.x, -a.y };
        }
    };

    using Vec2  = TVec2<float>;
    using IVec2 = TVec2<std::int32_t>;
    using UVec2 = TVec2<std::uint32_t>;

    [[nodiscard]] constexpr float Dot(const Vec2& a, const Vec2& b) noexcept
    {
        return a.x * b.x + a.y * b.y;
    }
    [[nodiscard]] constexpr float LengthSquared(const Vec2& v) noexcept
    {
        return Dot(v, v);
    }
    [[nodiscard]] inline float Length(const Vec2& v) noexcept
    {
        return std::sqrt(LengthSquared(v));
    }
    [[nodiscard]] inline float Distance(const Vec2& a, const Vec2& b) noexcept
    {
        return Length(a - b);
    }
    [[nodiscard]] inline Vec2 Normalize(const Vec2& v) noexcept
    {
        return v * (1.0f / Length(v));
    }
    [[nodiscard]] constexpr Vec2 Mix(
        const Vec2& a, const Vec2& b, float t) noexcept
    {
        return a + (b - a) * t;
    }
    [[nodiscard]] constexpr Vec2 Min(const Vec2& a, const Vec2& b) noexcept
    {
        return { std::min(a.x, b.x), std::min(a.y, b.y) };
    }
    [[nodiscard]] constexpr Vec2 Max(const Vec2& a, const Vec2& b) noexcept
    {
        return { std::max(a.x, b.x), std::max(a.y, b.y) };
    }

} // namespace FREYA_NAMESPACE
