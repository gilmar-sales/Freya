#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Scalar.hpp"
#include "Freya/Math/Vec2.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    template <typename T>
    struct TVec4;

    template <typename T>
    struct TVec3
    {
        T x {};
        T y {};
        T z {};

        constexpr TVec3() noexcept = default;
        constexpr explicit TVec3(T s) noexcept : x(s), y(s), z(s) {}
        constexpr TVec3(T x, T y, T z) noexcept : x(x), y(y), z(z) {}
        constexpr TVec3(const TVec2<T>& v, T z) noexcept : x(v.x), y(v.y), z(z)
        {
        }
        template <typename U>
        constexpr explicit TVec3(const TVec3<U>& v) noexcept :
            x(static_cast<T>(v.x)), y(static_cast<T>(v.y)),
            z(static_cast<T>(v.z))
        {
        }
        template <typename U>
        constexpr explicit TVec3(const TVec4<U>& v) noexcept :
            x(static_cast<T>(v.x)), y(static_cast<T>(v.y)),
            z(static_cast<T>(v.z))
        {
        }

        [[nodiscard]] constexpr T& operator[](std::size_t i) noexcept
        {
            switch (i)
            {
                case 0:
                    return x;
                case 1:
                    return y;
                default:
                    return z;
            }
        }
        [[nodiscard]] constexpr const T& operator[](
            std::size_t i) const noexcept
        {
            switch (i)
            {
                case 0:
                    return x;
                case 1:
                    return y;
                default:
                    return z;
            }
        }

        [[nodiscard]] friend constexpr bool operator==(
            const TVec3&, const TVec3&) noexcept = default;

        constexpr TVec3& operator+=(const TVec3& o) noexcept
        {
            x += o.x;
            y += o.y;
            z += o.z;
            return *this;
        }
        constexpr TVec3& operator+=(T s) noexcept
        {
            x += s;
            y += s;
            z += s;
            return *this;
        }
        constexpr TVec3& operator-=(const TVec3& o) noexcept
        {
            x -= o.x;
            y -= o.y;
            z -= o.z;
            return *this;
        }
        constexpr TVec3& operator-=(T s) noexcept
        {
            x -= s;
            y -= s;
            z -= s;
            return *this;
        }
        constexpr TVec3& operator*=(const TVec3& o) noexcept
        {
            x *= o.x;
            y *= o.y;
            z *= o.z;
            return *this;
        }
        constexpr TVec3& operator*=(T s) noexcept
        {
            x *= s;
            y *= s;
            z *= s;
            return *this;
        }
        constexpr TVec3& operator/=(const TVec3& o) noexcept
        {
            x /= o.x;
            y /= o.y;
            z /= o.z;
            return *this;
        }
        constexpr TVec3& operator/=(T s) noexcept
        {
            x /= s;
            y /= s;
            z /= s;
            return *this;
        }

        [[nodiscard]] friend constexpr TVec3 operator+(TVec3        a,
                                                       const TVec3& b) noexcept
        {
            return a += b;
        }
        [[nodiscard]] friend constexpr TVec3 operator+(TVec3 a, T s) noexcept
        {
            return a += s;
        }
        [[nodiscard]] friend constexpr TVec3 operator+(T            s,
                                                       const TVec3& b) noexcept
        {
            return TVec3(s) + b;
        }
        [[nodiscard]] friend constexpr TVec3 operator-(TVec3        a,
                                                       const TVec3& b) noexcept
        {
            return a -= b;
        }
        [[nodiscard]] friend constexpr TVec3 operator-(TVec3 a, T s) noexcept
        {
            return a -= s;
        }
        [[nodiscard]] friend constexpr TVec3 operator-(T            s,
                                                       const TVec3& b) noexcept
        {
            return TVec3(s) - b;
        }
        [[nodiscard]] friend constexpr TVec3 operator*(TVec3        a,
                                                       const TVec3& b) noexcept
        {
            return a *= b;
        }
        [[nodiscard]] friend constexpr TVec3 operator*(TVec3 a, T s) noexcept
        {
            return a *= s;
        }
        [[nodiscard]] friend constexpr TVec3 operator*(T            s,
                                                       const TVec3& b) noexcept
        {
            return TVec3(s) * b;
        }
        [[nodiscard]] friend constexpr TVec3 operator/(TVec3        a,
                                                       const TVec3& b) noexcept
        {
            return a /= b;
        }
        [[nodiscard]] friend constexpr TVec3 operator/(TVec3 a, T s) noexcept
        {
            return a /= s;
        }
        [[nodiscard]] friend constexpr TVec3 operator/(T            s,
                                                       const TVec3& b) noexcept
        {
            return TVec3(s) / b;
        }
        [[nodiscard]] friend constexpr TVec3 operator-(const TVec3& a) noexcept
        {
            return { -a.x, -a.y, -a.z };
        }
    };

    using Vec3  = TVec3<float>;
    using IVec3 = TVec3<std::int32_t>;
    using UVec3 = TVec3<std::uint32_t>;

    [[nodiscard]] constexpr float Dot(const Vec3& a, const Vec3& b) noexcept
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }
    [[nodiscard]] constexpr float LengthSquared(const Vec3& v) noexcept
    {
        return Dot(v, v);
    }
    [[nodiscard]] inline float Length(const Vec3& v) noexcept
    {
        return std::sqrt(LengthSquared(v));
    }
    [[nodiscard]] inline float Distance(const Vec3& a, const Vec3& b) noexcept
    {
        return Length(a - b);
    }
    [[nodiscard]] inline Vec3 Normalize(const Vec3& v) noexcept
    {
        return v * (1.0f / Length(v));
    }
    [[nodiscard]] constexpr Vec3 Mix(const Vec3& a, const Vec3& b,
                                     float t) noexcept
    {
        return a + (b - a) * t;
    }
    [[nodiscard]] constexpr Vec3 Min(const Vec3& a, const Vec3& b) noexcept
    {
        return { std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z) };
    }
    [[nodiscard]] constexpr Vec3 Max(const Vec3& a, const Vec3& b) noexcept
    {
        return { std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z) };
    }
    [[nodiscard]] constexpr Vec3 Abs(const Vec3& a) noexcept
    {
        return { std::abs(a.x), std::abs(a.y), std::abs(a.z) };
    }
    [[nodiscard]] inline Vec3 Floor(const Vec3& a) noexcept
    {
        return { std::floor(a.x), std::floor(a.y), std::floor(a.z) };
    }
    [[nodiscard]] constexpr Vec3 Cross(const Vec3& a, const Vec3& b) noexcept
    {
        return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                 a.x * b.y - a.y * b.x };
    }

} // namespace FREYA_NAMESPACE
