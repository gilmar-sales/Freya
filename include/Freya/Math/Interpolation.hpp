#pragma once

/**
 * @file Interpolation.hpp
 * @brief Interpolation, easing and frame-rate independent smoothing for
 *        gameplay code (scalars, Vec3 and Quat).
 */

#include "Freya/Config.hpp"
#include "Freya/Math/Constants.hpp"
#include "Freya/Math/Quat.hpp"
#include "Freya/Math/Scalar.hpp"
#include "Freya/Math/Vec3.hpp"

#include <algorithm>
#include <cmath>

namespace FREYA_NAMESPACE
{
    /** @brief t such that Mix(a, b, t) == v. Returns 0 when a == b. */
    [[nodiscard]] constexpr float InverseLerp(float a, float b,
                                              float v) noexcept
    {
        return a == b ? 0.0f : (v - a) / (b - a);
    }

    /** @brief Maps @p v from [inLo, inHi] to [outLo, outHi] (unclamped). */
    [[nodiscard]] constexpr float Remap(float v, float inLo, float inHi,
                                        float outLo, float outHi) noexcept
    {
        return Mix(outLo, outHi, InverseLerp(inLo, inHi, v));
    }

    /** @brief Hermite 3t^2 - 2t^3 between the edges; clamped to [0, 1]. */
    [[nodiscard]] constexpr float SmoothStep(float e0, float e1,
                                             float x) noexcept
    {
        const float t = Clamp(InverseLerp(e0, e1, x), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /** @brief Perlin 6t^5 - 15t^4 + 10t^3 between the edges; clamped. */
    [[nodiscard]] constexpr float SmootherStep(float e0, float e1,
                                               float x) noexcept
    {
        const float t = Clamp(InverseLerp(e0, e1, x), 0.0f, 1.0f);
        return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    }

    /** @brief Wraps @p t into [0, length). */
    [[nodiscard]] inline float Repeat(float t, float length) noexcept
    {
        return Clamp(t - std::floor(t / length) * length, 0.0f, length);
    }

    /** @brief Bounces @p t between 0 and @p length. */
    [[nodiscard]] inline float PingPong(float t, float length) noexcept
    {
        t = Repeat(t, length * 2.0f);
        return length - std::abs(t - length);
    }

    /** @brief Moves @p current toward @p target by at most @p maxDelta. */
    [[nodiscard]] constexpr float MoveTowards(float current, float target,
                                              float maxDelta) noexcept
    {
        const float d = target - current;
        if (d > -maxDelta && d < maxDelta)
            return target;
        return current + (d > 0.0f ? maxDelta : -maxDelta);
    }

    /** @brief Vec3 version; never overshoots @p target. */
    [[nodiscard]] inline Vec3 MoveTowards(
        const Vec3& current, const Vec3& target, float maxDelta) noexcept
    {
        const Vec3  d   = target - current;
        const float len = Length(d);
        if (len <= maxDelta || len < Epsilon)
            return target;
        return current + d * (maxDelta / len);
    }

    /**
     * @brief Frame-rate independent replacement for
     *        `a = Mix(a, b, k)` per frame.
     *
     * Moves @p a toward @p b exponentially; @p lambda is the decay rate in
     * 1/seconds (higher is snappier). The result after N frames of dt/N
     * equals one frame of dt.
     */
    [[nodiscard]] inline float ExpDecay(float a, float b, float lambda,
                                        float dt) noexcept
    {
        return b + (a - b) * std::exp(-lambda * dt);
    }

    [[nodiscard]] inline Vec3 ExpDecay(const Vec3& a, const Vec3& b,
                                       float lambda, float dt) noexcept
    {
        return b + (a - b) * std::exp(-lambda * dt);
    }

    /**
     * @brief Critically damped spring toward @p target (Unity-style).
     *
     * @p velocity is state owned by the caller and updated in place.
     * @p smoothTime is roughly the time to reach the target.
     */
    [[nodiscard]] inline float SmoothDamp(
        float  current,
        float  target,
        float& velocity,
        float  smoothTime,
        float  dt,
        float  maxSpeed = INFINITY) noexcept
    {
        smoothTime    = std::max(0.0001f, smoothTime);
        const float w = 2.0f / smoothTime;
        const float x = w * dt;
        const float damp =
            1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);

        const float maxChange = maxSpeed * smoothTime;
        float       change    = Clamp(current - target, -maxChange, maxChange);
        const float goal      = current - change;

        const float temp = (velocity + w * change) * dt;
        velocity         = (velocity - w * temp) * damp;
        float out        = goal + (change + temp) * damp;

        // Do not overshoot.
        if ((target - current > 0.0f) == (out > target))
        {
            out      = target;
            velocity = (out - target) / dt;
        }
        return out;
    }

    [[nodiscard]] inline Vec3 SmoothDamp(
        const Vec3& current,
        const Vec3& target,
        Vec3&       velocity,
        float       smoothTime,
        float       dt,
        float       maxSpeed = INFINITY) noexcept
    {
        return { SmoothDamp(current.x, target.x, velocity.x, smoothTime, dt,
                            maxSpeed),
                 SmoothDamp(current.y, target.y, velocity.y, smoothTime, dt,
                            maxSpeed),
                 SmoothDamp(current.z, target.z, velocity.z, smoothTime, dt,
                            maxSpeed) };
    }

    /** @brief Cubic Hermite between p0 and p1 with tangents m0, m1. */
    [[nodiscard]] constexpr Vec3 Hermite(const Vec3& p0, const Vec3& m0,
                                         const Vec3& p1, const Vec3& m1,
                                         float t) noexcept
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        return p0 * (2.0f * t3 - 3.0f * t2 + 1.0f) + m0 * (t3 - 2.0f * t2 + t) +
               p1 * (-2.0f * t3 + 3.0f * t2) + m1 * (t3 - t2);
    }

    /** @brief Uniform Catmull-Rom through p1..p2; p0 and p3 shape the ends. */
    [[nodiscard]] constexpr Vec3 CatmullRom(const Vec3& p0, const Vec3& p1,
                                            const Vec3& p2, const Vec3& p3,
                                            float t) noexcept
    {
        return Hermite(p1, (p2 - p0) * 0.5f, p2, (p3 - p1) * 0.5f, t);
    }

    /** @brief Cubic Bezier with control points p0..p3. */
    [[nodiscard]] constexpr Vec3 Bezier(const Vec3& p0, const Vec3& p1,
                                        const Vec3& p2, const Vec3& p3,
                                        float t) noexcept
    {
        const float u = 1.0f - t;
        return p0 * (u * u * u) + p1 * (3.0f * u * u * t) +
               p2 * (3.0f * u * t * t) + p3 * (t * t * t);
    }

    // ---- Quaternions ------------------------------------------------------

    /** @brief Normalized linear interpolation (shortest arc, cheaper). */
    [[nodiscard]] inline Quat Nlerp(const Quat& a, Quat b, float t) noexcept
    {
        if (Dot(a, b) < 0.0f)
            b = -b;
        return Normalize(a * (1.0f - t) + b * t);
    }

    /** @brief Angle in radians (0..Pi) of the shortest arc from a to b. */
    [[nodiscard]] inline float Angle(const Quat& a, const Quat& b) noexcept
    {
        const float d = Clamp(std::abs(Dot(a, b)), 0.0f, 1.0f);
        return 2.0f * std::acos(d);
    }

    /** @brief Rotates @p from toward @p to by at most @p maxRadians. */
    [[nodiscard]] inline Quat RotateTowards(const Quat& from, const Quat& to,
                                            float maxRadians) noexcept
    {
        const float angle = Angle(from, to);
        if (angle < Epsilon)
            return to;
        return Slerp(from, to, std::min(1.0f, maxRadians / angle));
    }

    /** @brief Shortest rotation taking unit vector @p a onto @p b. */
    [[nodiscard]] inline Quat FromTo(const Vec3& a, const Vec3& b) noexcept
    {
        const float d = Dot(a, b);
        if (d < -1.0f + 1e-5f)
        {
            // Opposite vectors: any perpendicular axis works.
            Vec3 axis = Cross(Vec3 { 1.0f, 0.0f, 0.0f }, a);
            if (LengthSquared(axis) < 1e-6f)
                axis = Cross(Vec3 { 0.0f, 1.0f, 0.0f }, a);
            return AngleAxis(Pi, Normalize(axis));
        }
        const Vec3 c = Cross(a, b);
        return Normalize(Quat { c.x, c.y, c.z, 1.0f + d });
    }

    /**
     * @brief Rotation whose -Z axis points along @p forward with +Y as close
     *        to @p up as possible (right-handed, matches LookAt).
     *
     * Returns identity when @p forward is zero or parallel to @p up.
     */
    [[nodiscard]] inline Quat LookRotation(
        const Vec3& forward, const Vec3& up = { 0.0f, 1.0f, 0.0f }) noexcept
    {
        if (LengthSquared(forward) < 1e-12f)
            return Quat::Identity();
        const Vec3 f = Normalize(forward);
        Vec3       s = Cross(f, up);
        if (LengthSquared(s) < 1e-12f)
            return Quat::Identity();
        s            = Normalize(s);
        const Vec3 u = Cross(s, f);
        return ToQuat(Mat3 { s, u, -f });
    }

} // namespace FREYA_NAMESPACE
