#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Vec3.hpp"

#include <cstddef>

namespace FREYA_NAMESPACE
{
    /** @brief Column-major 3x3 matrix; memory layout matches GLSL mat3. */
    struct Mat3
    {
        Vec3 c[3] {};

        constexpr Mat3() noexcept = default;
        constexpr explicit Mat3(float d) noexcept :
            c { { d, 0, 0 }, { 0, d, 0 }, { 0, 0, d } }
        {
        }
        constexpr Mat3(const Vec3& c0, const Vec3& c1, const Vec3& c2) noexcept
            : c { c0, c1, c2 }
        {
        }

        /** @brief Upper-left 3x3 of a 4x4 matrix (glm::mat3(mat4)). */
        template <typename M>
            requires requires(const M& m) { m[3].w; }
        constexpr explicit Mat3(const M& m) noexcept :
            c { { m[0].x, m[0].y, m[0].z },
                { m[1].x, m[1].y, m[1].z },
                { m[2].x, m[2].y, m[2].z } }
        {
        }

        [[nodiscard]] static constexpr Mat3 Identity() noexcept
        {
            return Mat3(1.0f);
        }

        [[nodiscard]] constexpr Vec3& operator[](std::size_t i) noexcept
        {
            return c[i];
        }
        [[nodiscard]] constexpr const Vec3& operator[](
            std::size_t i) const noexcept
        {
            return c[i];
        }

        [[nodiscard]] friend constexpr bool operator==(const Mat3& a,
                                                       const Mat3& b) noexcept
        {
            return a.c[0] == b.c[0] && a.c[1] == b.c[1] && a.c[2] == b.c[2];
        }
    };

    [[nodiscard]] constexpr Vec3 operator*(const Mat3& m,
                                           const Vec3& v) noexcept
    {
        return m[0] * v.x + m[1] * v.y + m[2] * v.z;
    }

    [[nodiscard]] constexpr Vec3 operator*(const Vec3& v,
                                           const Mat3& m) noexcept
    {
        return { Dot(v, m[0]), Dot(v, m[1]), Dot(v, m[2]) };
    }

    [[nodiscard]] constexpr Mat3 operator*(const Mat3& a,
                                           const Mat3& b) noexcept
    {
        return { a * b[0], a * b[1], a * b[2] };
    }

    [[nodiscard]] constexpr Mat3 operator*(const Mat3& m, float s) noexcept
    {
        return { m[0] * s, m[1] * s, m[2] * s };
    }

    [[nodiscard]] constexpr Mat3 operator+(const Mat3& a,
                                           const Mat3& b) noexcept
    {
        return { a[0] + b[0], a[1] + b[1], a[2] + b[2] };
    }

    [[nodiscard]] constexpr Mat3 operator-(const Mat3& a,
                                           const Mat3& b) noexcept
    {
        return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
    }

    [[nodiscard]] constexpr Mat3 Transpose(const Mat3& m) noexcept
    {
        return { { m[0].x, m[1].x, m[2].x },
                 { m[0].y, m[1].y, m[2].y },
                 { m[0].z, m[1].z, m[2].z } };
    }

    [[nodiscard]] constexpr float Determinant(const Mat3& m) noexcept
    {
        return Dot(m[0], Cross(m[1], m[2]));
    }

    /** @brief Inverse via adjugate; undefined result for singular input. */
    [[nodiscard]] constexpr Mat3 Inverse(const Mat3& m) noexcept
    {
        const Vec3  r0  = Cross(m[1], m[2]);
        const Vec3  r1  = Cross(m[2], m[0]);
        const Vec3  r2  = Cross(m[0], m[1]);
        const float inv = 1.0f / Dot(m[0], r0);
        return Transpose(Mat3(r0, r1, r2)) * inv;
    }

} // namespace FREYA_NAMESPACE
