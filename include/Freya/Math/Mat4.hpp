#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Mat3.hpp"
#include "Freya/Math/Vec4.hpp"

#include <cstddef>
#include <cstring>

namespace FREYA_NAMESPACE
{
    /** @brief Column-major 4x4 matrix; memory layout matches GLSL mat4. */
    struct Mat4
    {
        Vec4 c[4] {};

        constexpr Mat4() noexcept = default;
        constexpr explicit Mat4(float d) noexcept :
            c { { d, 0, 0, 0 }, { 0, d, 0, 0 }, { 0, 0, d, 0 }, { 0, 0, 0, d } }
        {
        }
        constexpr Mat4(const Vec4& c0,
                       const Vec4& c1,
                       const Vec4& c2,
                       const Vec4& c3) noexcept : c { c0, c1, c2, c3 }
        {
        }
        constexpr explicit Mat4(const Mat3& m) noexcept :
            c { { m[0].x, m[0].y, m[0].z, 0 },
                { m[1].x, m[1].y, m[1].z, 0 },
                { m[2].x, m[2].y, m[2].z, 0 },
                { 0, 0, 0, 1 } }
        {
        }

        [[nodiscard]] static constexpr Mat4 Identity() noexcept
        {
            return Mat4(1.0f);
        }

        [[nodiscard]] constexpr Vec4& operator[](std::size_t i) noexcept
        {
            return c[i];
        }
        [[nodiscard]] constexpr const Vec4& operator[](
            std::size_t i) const noexcept
        {
            return c[i];
        }

        [[nodiscard]] friend constexpr bool operator==(const Mat4& a,
                                                       const Mat4& b) noexcept
        {
            return a.c[0] == b.c[0] && a.c[1] == b.c[1] && a.c[2] == b.c[2] &&
                   a.c[3] == b.c[3];
        }
    };

    [[nodiscard]] constexpr Vec4 operator*(const Mat4& m,
                                           const Vec4& v) noexcept
    {
        return m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3] * v.w;
    }

    /** @brief Row-vector product v * M (glm-compatible). */
    [[nodiscard]] constexpr Vec4 operator*(const Vec4& v,
                                           const Mat4& m) noexcept
    {
        return { Dot(v, m[0]), Dot(v, m[1]), Dot(v, m[2]), Dot(v, m[3]) };
    }

    [[nodiscard]] constexpr Mat4 operator*(const Mat4& a,
                                           const Mat4& b) noexcept
    {
        return { a * b[0], a * b[1], a * b[2], a * b[3] };
    }

    constexpr Mat4& operator*=(Mat4& a, const Mat4& b) noexcept
    {
        return a = a * b;
    }

    /** @brief Reads 16 column-major floats (glm::make_mat4). */
    [[nodiscard]] inline Mat4 MakeMat4(const float* p) noexcept
    {
        Mat4 r;
        std::memcpy(&r, p, sizeof(Mat4));
        return r;
    }

    [[nodiscard]] constexpr Mat4 operator*(const Mat4& m, float s) noexcept
    {
        return { m[0] * s, m[1] * s, m[2] * s, m[3] * s };
    }

    [[nodiscard]] constexpr Mat4 operator+(const Mat4& a,
                                           const Mat4& b) noexcept
    {
        return { a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3] };
    }

    [[nodiscard]] constexpr Mat4 operator-(const Mat4& a,
                                           const Mat4& b) noexcept
    {
        return { a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3] };
    }

    [[nodiscard]] constexpr Mat4 Transpose(const Mat4& m) noexcept
    {
        return { { m[0].x, m[1].x, m[2].x, m[3].x },
                 { m[0].y, m[1].y, m[2].y, m[3].y },
                 { m[0].z, m[1].z, m[2].z, m[3].z },
                 { m[0].w, m[1].w, m[2].w, m[3].w } };
    }

    /** @brief Upper-left 3x3 block. */
    [[nodiscard]] constexpr Mat3 ToMat3(const Mat4& m) noexcept
    {
        return { { m[0].x, m[0].y, m[0].z },
                 { m[1].x, m[1].y, m[1].z },
                 { m[2].x, m[2].y, m[2].z } };
    }

    /** @brief General inverse (cofactor expansion); undefined if singular. */
    [[nodiscard]] constexpr Mat4 Inverse(const Mat4& m) noexcept
    {
        const float a00 = m[0].x, a01 = m[0].y, a02 = m[0].z, a03 = m[0].w;
        const float a10 = m[1].x, a11 = m[1].y, a12 = m[1].z, a13 = m[1].w;
        const float a20 = m[2].x, a21 = m[2].y, a22 = m[2].z, a23 = m[2].w;
        const float a30 = m[3].x, a31 = m[3].y, a32 = m[3].z, a33 = m[3].w;

        const float b00 = a00 * a11 - a01 * a10;
        const float b01 = a00 * a12 - a02 * a10;
        const float b02 = a00 * a13 - a03 * a10;
        const float b03 = a01 * a12 - a02 * a11;
        const float b04 = a01 * a13 - a03 * a11;
        const float b05 = a02 * a13 - a03 * a12;
        const float b06 = a20 * a31 - a21 * a30;
        const float b07 = a20 * a32 - a22 * a30;
        const float b08 = a20 * a33 - a23 * a30;
        const float b09 = a21 * a32 - a22 * a31;
        const float b10 = a21 * a33 - a23 * a31;
        const float b11 = a22 * a33 - a23 * a32;

        const float inv = 1.0f / (b00 * b11 - b01 * b10 + b02 * b09 +
                                  b03 * b08 - b04 * b07 + b05 * b06);

        return {
            { (a11 * b11 - a12 * b10 + a13 * b09) * inv,
              (a02 * b10 - a01 * b11 - a03 * b09) * inv,
              (a31 * b05 - a32 * b04 + a33 * b03) * inv,
              (a22 * b04 - a21 * b05 - a23 * b03) * inv },
            { (a12 * b08 - a10 * b11 - a13 * b07) * inv,
              (a00 * b11 - a02 * b08 + a03 * b07) * inv,
              (a32 * b02 - a30 * b05 - a33 * b01) * inv,
              (a20 * b05 - a22 * b02 + a23 * b01) * inv },
            { (a10 * b10 - a11 * b08 + a13 * b06) * inv,
              (a01 * b08 - a00 * b10 - a03 * b06) * inv,
              (a30 * b04 - a31 * b02 + a33 * b00) * inv,
              (a21 * b02 - a20 * b04 - a23 * b00) * inv },
            { (a11 * b07 - a10 * b09 - a12 * b06) * inv,
              (a00 * b09 - a01 * b07 + a02 * b06) * inv,
              (a31 * b01 - a30 * b03 - a32 * b00) * inv,
              (a20 * b03 - a21 * b01 + a22 * b00) * inv },
        };
    }

} // namespace FREYA_NAMESPACE
