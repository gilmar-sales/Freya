#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Scalar.hpp"
#include "Freya/Math/Vec2.hpp"
#include "Freya/Math/Vec3.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    template <typename T>
    struct TVec4
    {
        T x {};
        T y {};
        T z {};
        T w {};

        constexpr TVec4() noexcept = default;
        constexpr explicit TVec4(T s) noexcept : x(s), y(s), z(s), w(s) {}
        constexpr TVec4(T x, T y, T z, T w) noexcept : x(x), y(y), z(z), w(w) {}
        constexpr TVec4(const TVec3<T>& v, T w) noexcept :
            x(v.x), y(v.y), z(v.z), w(w)
        {
        }
        constexpr TVec4(const TVec2<T>& xy, const TVec2<T>& zw) noexcept :
            x(xy.x), y(xy.y), z(zw.x), w(zw.y)
        {
        }
        constexpr TVec4(const TVec2<T>& v, T z, T w) noexcept :
            x(v.x), y(v.y), z(z), w(w)
        {
        }
        template <typename U>
        constexpr explicit TVec4(const TVec4<U>& v) noexcept :
            x(static_cast<T>(v.x)), y(static_cast<T>(v.y)),
            z(static_cast<T>(v.z)), w(static_cast<T>(v.w))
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
                case 2:
                    return z;
                default:
                    return w;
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
                case 2:
                    return z;
                default:
                    return w;
            }
        }

        [[nodiscard]] friend constexpr bool operator==(
            const TVec4&, const TVec4&) noexcept = default;

        constexpr TVec4& operator+=(const TVec4& o) noexcept
        {
            x += o.x;
            y += o.y;
            z += o.z;
            w += o.w;
            return *this;
        }
        constexpr TVec4& operator+=(T s) noexcept
        {
            x += s;
            y += s;
            z += s;
            w += s;
            return *this;
        }
        constexpr TVec4& operator-=(const TVec4& o) noexcept
        {
            x -= o.x;
            y -= o.y;
            z -= o.z;
            w -= o.w;
            return *this;
        }
        constexpr TVec4& operator-=(T s) noexcept
        {
            x -= s;
            y -= s;
            z -= s;
            w -= s;
            return *this;
        }
        constexpr TVec4& operator*=(const TVec4& o) noexcept
        {
            x *= o.x;
            y *= o.y;
            z *= o.z;
            w *= o.w;
            return *this;
        }
        constexpr TVec4& operator*=(T s) noexcept
        {
            x *= s;
            y *= s;
            z *= s;
            w *= s;
            return *this;
        }
        constexpr TVec4& operator/=(const TVec4& o) noexcept
        {
            x /= o.x;
            y /= o.y;
            z /= o.z;
            w /= o.w;
            return *this;
        }
        constexpr TVec4& operator/=(T s) noexcept
        {
            x /= s;
            y /= s;
            z /= s;
            w /= s;
            return *this;
        }

        [[nodiscard]] friend constexpr TVec4 operator+(TVec4        a,
                                                       const TVec4& b) noexcept
        {
            return a += b;
        }
        [[nodiscard]] friend constexpr TVec4 operator+(TVec4 a, T s) noexcept
        {
            return a += s;
        }
        [[nodiscard]] friend constexpr TVec4 operator+(T            s,
                                                       const TVec4& b) noexcept
        {
            return TVec4(s) + b;
        }
        [[nodiscard]] friend constexpr TVec4 operator-(TVec4        a,
                                                       const TVec4& b) noexcept
        {
            return a -= b;
        }
        [[nodiscard]] friend constexpr TVec4 operator-(TVec4 a, T s) noexcept
        {
            return a -= s;
        }
        [[nodiscard]] friend constexpr TVec4 operator-(T            s,
                                                       const TVec4& b) noexcept
        {
            return TVec4(s) - b;
        }
        [[nodiscard]] friend constexpr TVec4 operator*(TVec4        a,
                                                       const TVec4& b) noexcept
        {
            return a *= b;
        }
        [[nodiscard]] friend constexpr TVec4 operator*(TVec4 a, T s) noexcept
        {
            return a *= s;
        }
        [[nodiscard]] friend constexpr TVec4 operator*(T            s,
                                                       const TVec4& b) noexcept
        {
            return TVec4(s) * b;
        }
        [[nodiscard]] friend constexpr TVec4 operator/(TVec4        a,
                                                       const TVec4& b) noexcept
        {
            return a /= b;
        }
        [[nodiscard]] friend constexpr TVec4 operator/(TVec4 a, T s) noexcept
        {
            return a /= s;
        }
        [[nodiscard]] friend constexpr TVec4 operator/(T            s,
                                                       const TVec4& b) noexcept
        {
            return TVec4(s) / b;
        }
        [[nodiscard]] friend constexpr TVec4 operator-(const TVec4& a) noexcept
        {
            return { -a.x, -a.y, -a.z, -a.w };
        }
    };

    using Vec4  = TVec4<float>;
    using IVec4 = TVec4<std::int32_t>;
    using UVec4 = TVec4<std::uint32_t>;

    [[nodiscard]] constexpr float Dot(const Vec4& a, const Vec4& b) noexcept
    {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }
    [[nodiscard]] constexpr float LengthSquared(const Vec4& v) noexcept
    {
        return Dot(v, v);
    }
    [[nodiscard]] inline float Length(const Vec4& v) noexcept
    {
        return std::sqrt(LengthSquared(v));
    }
    [[nodiscard]] inline float Distance(const Vec4& a, const Vec4& b) noexcept
    {
        return Length(a - b);
    }
    [[nodiscard]] inline Vec4 Normalize(const Vec4& v) noexcept
    {
        return v * (1.0f / Length(v));
    }
    [[nodiscard]] constexpr Vec4 Mix(const Vec4& a, const Vec4& b,
                                     float t) noexcept
    {
        return a + (b - a) * t;
    }
    [[nodiscard]] constexpr Vec4 Min(const Vec4& a, const Vec4& b) noexcept
    {
        return { std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z),
                 std::min(a.w, b.w) };
    }
    [[nodiscard]] constexpr Vec4 Max(const Vec4& a, const Vec4& b) noexcept
    {
        return { std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z),
                 std::max(a.w, b.w) };
    }
    [[nodiscard]] constexpr Vec4 Abs(const Vec4& a) noexcept
    {
        return { std::abs(a.x), std::abs(a.y), std::abs(a.z), std::abs(a.w) };
    }
    [[nodiscard]] inline Vec4 Floor(const Vec4& a) noexcept
    {
        return { std::floor(a.x), std::floor(a.y), std::floor(a.z),
                 std::floor(a.w) };
    }

} // namespace FREYA_NAMESPACE
