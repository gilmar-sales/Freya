#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Mat4.hpp"
#include "Freya/Math/Vec3.hpp"

#include <cmath>

namespace FREYA_NAMESPACE
{
    /** @brief Returns @p m * T(v). */
    [[nodiscard]] constexpr Mat4 Translate(const Mat4& m,
                                           const Vec3& v) noexcept
    {
        Mat4 r = m;
        r[3]   = m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3];
        return r;
    }

    /** @brief Returns @p m * S(v). */
    [[nodiscard]] constexpr Mat4 Scale(const Mat4& m, const Vec3& v) noexcept
    {
        return { m[0] * v.x, m[1] * v.y, m[2] * v.z, m[3] };
    }

    /** @brief Returns @p m * R(radians, axis); @p axis is normalized here. */
    [[nodiscard]] inline Mat4 Rotate(const Mat4& m, float radians,
                                     const Vec3& axis) noexcept
    {
        const float c    = std::cos(radians);
        const float s    = std::sin(radians);
        const Vec3  a    = Normalize(axis);
        const Vec3  t    = a * (1.0f - c);
        const Vec3  col0 = { c + t.x * a.x, t.x * a.y + s * a.z,
                             t.x * a.z - s * a.y };
        const Vec3  col1 = { t.y * a.x - s * a.z, c + t.y * a.y,
                             t.y * a.z + s * a.x };
        const Vec3  col2 = { t.z * a.x + s * a.y, t.z * a.y - s * a.x,
                             c + t.z * a.z };
        return { m[0] * col0.x + m[1] * col0.y + m[2] * col0.z,
                 m[0] * col1.x + m[1] * col1.y + m[2] * col1.z,
                 m[0] * col2.x + m[1] * col2.y + m[2] * col2.z, m[3] };
    }

    /** @brief Right-handed view matrix looking from @p eye to @p center. */
    [[nodiscard]] inline Mat4 LookAt(const Vec3& eye, const Vec3& center,
                                     const Vec3& up) noexcept
    {
        const Vec3 f = Normalize(center - eye);
        const Vec3 s = Normalize(Cross(f, up));
        const Vec3 u = Cross(s, f);
        return { { s.x, u.x, -f.x, 0.0f },
                 { s.y, u.y, -f.y, 0.0f },
                 { s.z, u.z, -f.z, 0.0f },
                 { -Dot(s, eye), -Dot(u, eye), Dot(f, eye), 1.0f } };
    }

    [[nodiscard]] constexpr Mat3 InverseTranspose(const Mat3& m) noexcept
    {
        return Transpose(Inverse(m));
    }

    [[nodiscard]] constexpr Mat4 InverseTranspose(const Mat4& m) noexcept
    {
        if !consteval
        {
            // inverse(transpose(m)): the columns of m are the rows to invert,
            // so no transpose step is needed.
            using detail::Shuffle;
            return detail::CofactorInverse(
                Shuffle<1, 0, 3, 2>(detail::Load(m[0])),
                Shuffle<1, 0, 3, 2>(detail::Load(m[1])),
                Shuffle<1, 0, 3, 2>(detail::Load(m[2])),
                Shuffle<1, 0, 3, 2>(detail::Load(m[3])),
                { m[0].x, m[1].x, m[2].x, m[3].x });
        }
        return Transpose(detail::InverseScalar(m));
    }

} // namespace FREYA_NAMESPACE
