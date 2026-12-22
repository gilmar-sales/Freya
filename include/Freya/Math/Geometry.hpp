#pragma once

/**
 * @file Geometry.hpp
 * @brief Bounding volumes, rays and intersection queries for gameplay code
 *        (picking, raycasts, triggers, visibility).
 *
 * Conventions: right-handed, a Plane is `Dot(normal, p) + d == 0` and points
 * with a positive signed distance are on the side the normal faces. Ray
 * queries return the distance `t` along the ray (`origin + dir * t`), or
 * `std::nullopt` on a miss. Ray directions must be normalized.
 */

#include "Freya/Config.hpp"
#include "Freya/Math/Constants.hpp"
#include "Freya/Math/Mat4.hpp"
#include "Freya/Math/Quat.hpp"
#include "Freya/Math/Vec3.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace FREYA_NAMESPACE
{
    /** @brief Position / rotation / scale; applied in S, R, T order. */
    struct Transform
    {
        Vec3 position { 0.0f };
        Quat rotation {};
        Vec3 scale { 1.0f };

        [[nodiscard]] Mat4 ToMatrix() const noexcept
        {
            Mat4 m = ToMat4(rotation);
            m[0]   = m[0] * scale.x;
            m[1]   = m[1] * scale.y;
            m[2]   = m[2] * scale.z;
            m[3]   = Vec4(position.x, position.y, position.z, 1.0f);
            return m;
        }

        [[nodiscard]] Vec3 TransformPoint(const Vec3& p) const noexcept
        {
            return position + rotation * (p * scale);
        }

        /** @brief Rotates only (ignores scale and position). */
        [[nodiscard]] Vec3 TransformDirection(const Vec3& d) const noexcept
        {
            return rotation * d;
        }

        [[nodiscard]] Vec3 Forward() const noexcept
        {
            return rotation * Vec3 { 0.0f, 0.0f, -1.0f };
        }
        [[nodiscard]] Vec3 Right() const noexcept
        {
            return rotation * Vec3 { 1.0f, 0.0f, 0.0f };
        }
        [[nodiscard]] Vec3 Up() const noexcept
        {
            return rotation * Vec3 { 0.0f, 1.0f, 0.0f };
        }

        /**
         * @brief Inverse transform. Exact for uniform scale; for non-uniform
         *        scale combined with rotation the true inverse is not a TRS.
         */
        [[nodiscard]] Transform Inverse() const noexcept
        {
            const Vec3 invScale { 1.0f / scale.x, 1.0f / scale.y,
                                  1.0f / scale.z };
            const Quat invRot = Conjugate(rotation);
            return { invRot * (-position) * invScale, invRot, invScale };
        }
    };

    /** @brief child-in-parent composition: `parent * child`. */
    [[nodiscard]] inline Transform operator*(const Transform& parent,
                                             const Transform& child) noexcept
    {
        return { parent.TransformPoint(child.position),
                 Normalize(parent.rotation * child.rotation),
                 parent.scale * child.scale };
    }

    struct Plane
    {
        Vec3  normal { 0.0f, 1.0f, 0.0f };
        float d = 0.0f;

        [[nodiscard]] static Plane FromPointNormal(const Vec3& point,
                                                   const Vec3& n) noexcept
        {
            const Vec3 nn = Normalize(n);
            return { nn, -Dot(nn, point) };
        }

        [[nodiscard]] float SignedDistance(const Vec3& p) const noexcept
        {
            return Dot(normal, p) + d;
        }

        [[nodiscard]] Vec3 ClosestPoint(const Vec3& p) const noexcept
        {
            return p - normal * SignedDistance(p);
        }

        /** @brief Rescales so that @c normal has unit length. */
        [[nodiscard]] Plane Normalized() const noexcept
        {
            const float inv = 1.0f / Length(normal);
            return { normal * inv, d * inv };
        }
    };

    struct Ray
    {
        Vec3 origin {};
        Vec3 direction { 0.0f, 0.0f, -1.0f };

        [[nodiscard]] Vec3 At(float t) const noexcept
        {
            return origin + direction * t;
        }
    };

    struct Sphere
    {
        Vec3  center {};
        float radius = 0.0f;
    };

    struct Aabb
    {
        Vec3 min {};
        Vec3 max {};

        [[nodiscard]] static Aabb FromCenterExtents(const Vec3& c,
                                                    const Vec3& e) noexcept
        {
            return { c - e, c + e };
        }

        /** @brief An empty box that any Expand() will overwrite. */
        [[nodiscard]] static Aabb Empty() noexcept
        {
            constexpr float inf = std::numeric_limits<float>::infinity();
            return { Vec3 { inf }, Vec3 { -inf } };
        }

        [[nodiscard]] Vec3 Center() const noexcept
        {
            return (min + max) * 0.5f;
        }
        [[nodiscard]] Vec3 Extents() const noexcept
        {
            return (max - min) * 0.5f;
        }

        void Expand(const Vec3& p) noexcept
        {
            min = Min(min, p);
            max = Max(max, p);
        }
        void Expand(const Aabb& o) noexcept
        {
            min = Min(min, o.min);
            max = Max(max, o.max);
        }

        [[nodiscard]] bool Contains(const Vec3& p) const noexcept
        {
            return p.x >= min.x && p.x <= max.x && p.y >= min.y &&
                   p.y <= max.y && p.z >= min.z && p.z <= max.z;
        }

        [[nodiscard]] Vec3 ClosestPoint(const Vec3& p) const noexcept
        {
            return Min(Max(p, min), max);
        }
    };

    /** @brief Tight AABB of @p box after transform @p m (Arvo's method). */
    [[nodiscard]] inline Aabb Transformed(const Aabb& box,
                                          const Mat4& m) noexcept
    {
        const Vec3 c = box.Center();
        const Vec3 e = box.Extents();
        const Vec3 nc { m[0].x * c.x + m[1].x * c.y + m[2].x * c.z + m[3].x,
                        m[0].y * c.x + m[1].y * c.y + m[2].y * c.z + m[3].y,
                        m[0].z * c.x + m[1].z * c.y + m[2].z * c.z + m[3].z };
        const Vec3 ne { std::abs(m[0].x) * e.x + std::abs(m[1].x) * e.y +
                            std::abs(m[2].x) * e.z,
                        std::abs(m[0].y) * e.x + std::abs(m[1].y) * e.y +
                            std::abs(m[2].y) * e.z,
                        std::abs(m[0].z) * e.x + std::abs(m[1].z) * e.y +
                            std::abs(m[2].z) * e.z };
        return Aabb::FromCenterExtents(nc, ne);
    }

    /** @brief Six planes with normals pointing inward. */
    struct Frustum
    {
        // left, right, bottom, top, near, far
        std::array<Plane, 6> planes {};

        /**
         * @brief Extracts the planes from a view-projection matrix.
         *
         * Assumes clip-space depth 0..1 (Vulkan). Works for reverse-Z too.
         */
        [[nodiscard]] static Frustum FromViewProjection(const Mat4& vp) noexcept
        {
            const auto row = [&](int i) {
                return Vec4 { vp[0][i], vp[1][i], vp[2][i], vp[3][i] };
            };
            const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);

            const auto make = [](const Vec4& v) {
                return Plane { { v.x, v.y, v.z }, v.w }.Normalized();
            };
            Frustum f;
            f.planes = { make(r3 + r0), make(r3 - r0), make(r3 + r1),
                         make(r3 - r1), make(r2),      make(r3 - r2) };
            return f;
        }
    };

    // ---- Overlap tests ----------------------------------------------------

    [[nodiscard]] inline bool Overlaps(const Aabb& a, const Aabb& b) noexcept
    {
        return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y &&
               a.max.y >= b.min.y && a.min.z <= b.max.z && a.max.z >= b.min.z;
    }

    [[nodiscard]] inline bool Overlaps(const Sphere& a,
                                       const Sphere& b) noexcept
    {
        const float r = a.radius + b.radius;
        return LengthSquared(a.center - b.center) <= r * r;
    }

    [[nodiscard]] inline bool Overlaps(const Aabb&   box,
                                       const Sphere& s) noexcept
    {
        return LengthSquared(box.ClosestPoint(s.center) - s.center) <=
               s.radius * s.radius;
    }

    [[nodiscard]] inline bool Overlaps(const Sphere& s,
                                       const Aabb&   box) noexcept
    {
        return Overlaps(box, s);
    }

    /** @brief Conservative: may report true for boxes just outside corners. */
    [[nodiscard]] inline bool Overlaps(const Frustum& f,
                                       const Aabb&    box) noexcept
    {
        const Vec3 c = box.Center();
        const Vec3 e = box.Extents();
        for (const Plane& p : f.planes)
        {
            const float r =
                e.x * std::abs(p.normal.x) + e.y * std::abs(p.normal.y) +
                e.z * std::abs(p.normal.z);
            if (p.SignedDistance(c) < -r)
                return false;
        }
        return true;
    }

    [[nodiscard]] inline bool Overlaps(const Frustum& f,
                                       const Sphere&  s) noexcept
    {
        for (const Plane& p : f.planes)
            if (p.SignedDistance(s.center) < -s.radius)
                return false;
        return true;
    }

    // ---- Ray queries ------------------------------------------------------

    /**
     * @brief Ray vs box (slab method). Returns the entry distance, or 0 when
     *        the origin is inside. Only hits with t >= 0 count.
     */
    [[nodiscard]] inline std::optional<float> Raycast(const Ray&  ray,
                                                      const Aabb& box) noexcept
    {
        float tMin = 0.0f;
        float tMax = std::numeric_limits<float>::infinity();
        for (int i = 0; i < 3; ++i)
        {
            const float o = ray.origin[i];
            const float d = ray.direction[i];
            if (std::abs(d) < 1e-12f)
            {
                if (o < box.min[i] || o > box.max[i])
                    return std::nullopt;
                continue;
            }
            const float inv = 1.0f / d;
            float       t0  = (box.min[i] - o) * inv;
            float       t1  = (box.max[i] - o) * inv;
            if (t0 > t1)
                std::swap(t0, t1);
            tMin = std::max(tMin, t0);
            tMax = std::min(tMax, t1);
            if (tMin > tMax)
                return std::nullopt;
        }
        return tMin;
    }

    /** @brief Ray vs sphere. Returns 0 when the origin is inside. */
    [[nodiscard]] inline std::optional<float> Raycast(const Ray&    ray,
                                                      const Sphere& s) noexcept
    {
        const Vec3  m = ray.origin - s.center;
        const float b = Dot(m, ray.direction);
        const float c = Dot(m, m) - s.radius * s.radius;
        if (c <= 0.0f)
            return 0.0f;
        if (b > 0.0f)
            return std::nullopt;
        const float disc = b * b - c;
        if (disc < 0.0f)
            return std::nullopt;
        return -b - std::sqrt(disc);
    }

    /** @brief Ray vs plane; misses when parallel or pointing away. */
    [[nodiscard]] inline std::optional<float> Raycast(const Ray&   ray,
                                                      const Plane& p) noexcept
    {
        const float denom = Dot(p.normal, ray.direction);
        if (std::abs(denom) < 1e-8f)
            return std::nullopt;
        const float t = -p.SignedDistance(ray.origin) / denom;
        if (t < 0.0f)
            return std::nullopt;
        return t;
    }

    /** @brief Moller-Trumbore; double sided. */
    [[nodiscard]] inline std::optional<float> Raycast(
        const Ray& ray, const Vec3& a, const Vec3& b, const Vec3& c) noexcept
    {
        const Vec3  e1  = b - a;
        const Vec3  e2  = c - a;
        const Vec3  p   = Cross(ray.direction, e2);
        const float det = Dot(e1, p);
        if (std::abs(det) < 1e-10f)
            return std::nullopt;
        const float inv = 1.0f / det;
        const Vec3  s   = ray.origin - a;
        const float u   = Dot(s, p) * inv;
        if (u < 0.0f || u > 1.0f)
            return std::nullopt;
        const Vec3  q = Cross(s, e1);
        const float v = Dot(ray.direction, q) * inv;
        if (v < 0.0f || u + v > 1.0f)
            return std::nullopt;
        const float t = Dot(e2, q) * inv;
        if (t < 0.0f)
            return std::nullopt;
        return t;
    }

    /**
     * @brief Ray from a pixel through the camera.
     *
     * @param ndc          Pointer in NDC, x and y in [-1, 1], in the same
     *                     convention as the matrix (flip Y if the projection
     * did).
     * @param invViewProj  Inverse of projection * view.
     * @param reverseZ     True when the projection maps near to depth 1.
     */
    [[nodiscard]] inline Ray ScreenRay(const Vec2& ndc,
                                       const Mat4& invViewProj,
                                       bool        reverseZ = false) noexcept
    {
        const auto unproject = [&](float z) {
            const Vec4 p = invViewProj * Vec4 { ndc.x, ndc.y, z, 1.0f };
            return Vec3 { p.x, p.y, p.z } / p.w;
        };
        const Vec3 nearP = unproject(reverseZ ? 1.0f : 0.0f);
        const Vec3 farP  = unproject(reverseZ ? 0.0f : 1.0f);
        return { nearP, Normalize(farP - nearP) };
    }

} // namespace FREYA_NAMESPACE
