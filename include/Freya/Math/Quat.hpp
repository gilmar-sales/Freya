#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Mat3.hpp"
#include "Freya/Math/Mat4.hpp"
#include "Freya/Math/Scalar.hpp"
#include "Freya/Math/Vec3.hpp"

namespace FREYA_NAMESPACE
{
    /** @brief Unit quaternion stored as (x, y, z, w); identity is w = 1. */
    struct Quat
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float w = 1.0f;

        constexpr Quat() noexcept = default;
        constexpr Quat(float x, float y, float z, float w) noexcept :
            x(x), y(y), z(z), w(w)
        {
        }

        [[nodiscard]] static constexpr Quat Identity() noexcept { return {}; }

        [[nodiscard]] friend constexpr bool operator==(
            const Quat&, const Quat&) noexcept = default;
    };

    [[nodiscard]] constexpr Quat operator*(const Quat& a,
                                           const Quat& b) noexcept
    {
        return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                 a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
                 a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x,
                 a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
    }

    constexpr Quat& operator*=(Quat& a, const Quat& b) noexcept
    {
        return a = a * b;
    }

    [[nodiscard]] constexpr Quat operator*(const Quat& q, float s) noexcept
    {
        return { q.x * s, q.y * s, q.z * s, q.w * s };
    }

    [[nodiscard]] constexpr Quat operator+(const Quat& a,
                                           const Quat& b) noexcept
    {
        return { a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w };
    }

    [[nodiscard]] constexpr Quat operator-(const Quat& q) noexcept
    {
        return { -q.x, -q.y, -q.z, -q.w };
    }

    [[nodiscard]] constexpr float Dot(const Quat& a, const Quat& b) noexcept
    {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }

    [[nodiscard]] inline float Length(const Quat& q) noexcept
    {
        return std::sqrt(Dot(q, q));
    }

    [[nodiscard]] inline Quat Normalize(const Quat& q) noexcept
    {
        return q * (1.0f / std::sqrt(Dot(q, q)));
    }

    [[nodiscard]] constexpr Quat Conjugate(const Quat& q) noexcept
    {
        return { -q.x, -q.y, -q.z, q.w };
    }

    /** @brief Inverse of a unit quaternion (its conjugate). */
    [[nodiscard]] constexpr Quat Inverse(const Quat& q) noexcept
    {
        return Conjugate(q) * (1.0f / Dot(q, q));
    }

    /** @brief Rotation of @p radians around the unit vector @p axis. */
    [[nodiscard]] inline Quat AngleAxis(float       radians,
                                        const Vec3& axis) noexcept
    {
        const float s = std::sin(radians * 0.5f);
        return { axis.x * s, axis.y * s, axis.z * s, std::cos(radians * 0.5f) };
    }

    /**
     * @brief Unit quaternion to (pitch, yaw, roll) in radians, as X, Y, Z
     *        components. The matching rotation is
     *        Rz(roll) * Ry(yaw) * Rx(pitch); yaw stays in [-pi/2, pi/2].
     */
    [[nodiscard]] inline Vec3 ToEulerAngles(const Quat& q) noexcept
    {
        const auto isZero = [](float a, float b) {
            return std::abs(a) <= Epsilon && std::abs(b) <= Epsilon;
        };

        const float pitchY = 2.0f * (q.y * q.z + q.w * q.x);
        const float pitchX = q.w * q.w - q.x * q.x - q.y * q.y + q.z * q.z;
        const float rollY  = 2.0f * (q.x * q.y + q.w * q.z);
        const float rollX  = q.w * q.w + q.x * q.x - q.y * q.y - q.z * q.z;

        // Gimbal lock (yaw = +-90 degrees): roll is folded into pitch.
        return {
            isZero(pitchX, pitchY) ? 2.0f * std::atan2(q.x, q.w)
                                   : std::atan2(pitchY, pitchX),
            std::asin(std::clamp(-2.0f * (q.x * q.z - q.w * q.y), -1.0f, 1.0f)),
            isZero(rollX, rollY) ? 0.0f : std::atan2(rollY, rollX)
        };
    }

    /** @brief Inverse of ToEulerAngles. */
    [[nodiscard]] inline Quat FromEulerAngles(const Vec3& radians) noexcept
    {
        const float cx = std::cos(radians.x * 0.5f);
        const float sx = std::sin(radians.x * 0.5f);
        const float cy = std::cos(radians.y * 0.5f);
        const float sy = std::sin(radians.y * 0.5f);
        const float cz = std::cos(radians.z * 0.5f);
        const float sz = std::sin(radians.z * 0.5f);
        return { sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz,
                 cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz };
    }

    /** @brief Rotates @p v by unit quaternion @p q. */
    [[nodiscard]] constexpr Vec3 operator*(const Quat& q,
                                           const Vec3& v) noexcept
    {
        const Vec3 u { q.x, q.y, q.z };
        const Vec3 t = Cross(u, v) * 2.0f;
        return v + t * q.w + Cross(u, t);
    }

    [[nodiscard]] constexpr Mat3 ToMat3(const Quat& q) noexcept
    {
        const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        return { { 1 - 2 * (yy + zz), 2 * (xy + wz), 2 * (xz - wy) },
                 { 2 * (xy - wz), 1 - 2 * (xx + zz), 2 * (yz + wx) },
                 { 2 * (xz + wy), 2 * (yz - wx), 1 - 2 * (xx + yy) } };
    }

    [[nodiscard]] constexpr Mat4 ToMat4(const Quat& q) noexcept
    {
        return Mat4(ToMat3(q));
    }

    /**
     * @brief Quaternion from a rotation matrix. Picks the largest diagonal
     *        term for stability (same branch rules as glm::quat_cast, so
     *        slightly non-orthogonal inputs decompose identically).
     */
    [[nodiscard]] inline Quat ToQuat(const Mat3& m) noexcept
    {
        const float fourX = m[0].x - m[1].y - m[2].z;
        const float fourY = m[1].y - m[0].x - m[2].z;
        const float fourZ = m[2].z - m[0].x - m[1].y;
        const float fourW = m[0].x + m[1].y + m[2].z;

        int   biggest     = 0;
        float fourBiggest = fourW;
        if (fourX > fourBiggest)
        {
            fourBiggest = fourX;
            biggest     = 1;
        }
        if (fourY > fourBiggest)
        {
            fourBiggest = fourY;
            biggest     = 2;
        }
        if (fourZ > fourBiggest)
        {
            fourBiggest = fourZ;
            biggest     = 3;
        }

        const float v    = std::sqrt(fourBiggest + 1.0f) * 0.5f;
        const float mult = 0.25f / v;

        switch (biggest)
        {
            case 1:
                return { v, (m[0].y + m[1].x) * mult, (m[2].x + m[0].z) * mult,
                         (m[1].z - m[2].y) * mult };
            case 2:
                return { (m[0].y + m[1].x) * mult, v, (m[1].z + m[2].y) * mult,
                         (m[2].x - m[0].z) * mult };
            case 3:
                return { (m[2].x + m[0].z) * mult, (m[1].z + m[2].y) * mult, v,
                         (m[0].y - m[1].x) * mult };
            default:
                return { (m[1].z - m[2].y) * mult, (m[2].x - m[0].z) * mult,
                         (m[0].y - m[1].x) * mult, v };
        }
    }

    [[nodiscard]] inline Quat ToQuat(const Mat4& m) noexcept
    {
        return ToQuat(ToMat3(m));
    }

    /** @brief Shortest-arc spherical interpolation. */
    [[nodiscard]] inline Quat Slerp(const Quat& a, Quat b, float t) noexcept
    {
        float cosTheta = Dot(a, b);
        if (cosTheta < 0.0f)
        {
            b        = -b;
            cosTheta = -cosTheta;
        }
        if (cosTheta > 1.0f - Epsilon)
            return Normalize(a * (1.0f - t) + b * t);

        const float theta = std::acos(cosTheta);
        const float sinT  = std::sin(theta);
        return a * (std::sin((1.0f - t) * theta) / sinT) +
               b * (std::sin(t * theta) / sinT);
    }

} // namespace FREYA_NAMESPACE
