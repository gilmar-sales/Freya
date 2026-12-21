#include "Freya/Core/DebugDraw.hpp"

#include <algorithm>
#include <cmath>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    namespace
    {
        void TangentBasis(const Vec3& axis, Vec3& T, Vec3& B)
        {
            const auto len = Length(axis);
            const auto n   = len > 1e-6f ? axis / len : Vec3(0.f, 1.f, 0.f);
            const auto up  = std::abs(n.y) < 0.99f ? Vec3(0.f, 1.f, 0.f)
                                                   : Vec3(1.f, 0.f, 0.f);
            T              = Normalize(Cross(up, n));
            B              = Cross(n, T);
        }
    } // namespace
    DebugDraw::DebugDraw(const std::uint32_t maxVertices) :
        mMaxVertices(std::max(2u, maxVertices))
    {
        mVerts.reserve(std::min(mMaxVertices, 4096u));
    }

    void DebugDraw::Clear()
    {
        mVerts.clear();
    }

    bool DebugDraw::pushVertex(const DebugDrawVertex& v)
    {
        if (mVerts.size() >= mMaxVertices)
            return false;
        mVerts.push_back(v);
        return true;
    }

    void DebugDraw::Line(const Vec3& a, const Vec3& b, const Vec4& color)
    {
        if (mVerts.size() + 2 > mMaxVertices)
            return;
        mVerts.push_back({ a, color });
        mVerts.push_back({ b, color });
    }

    void DebugDraw::Cross(const Vec3& center, const float size,
                          const Vec4& color)
    {
        Line(center + Vec3(size, 0, 0), center - Vec3(size, 0, 0), color);
        Line(center + Vec3(0, size, 0), center - Vec3(0, size, 0), color);
        Line(center + Vec3(0, 0, size), center - Vec3(0, 0, size), color);
    }

    void DebugDraw::Axes(const Mat4& transform, const float size)
    {
        const Vec3 o(transform[3]);
        const Vec3 x = o + Vec3(transform[0]) * size;
        const Vec3 y = o + Vec3(transform[1]) * size;
        const Vec3 z = o + Vec3(transform[2]) * size;
        Line(o, x, { 1.f, 0.2f, 0.2f, 1.f });
        Line(o, y, { 0.2f, 1.f, 0.2f, 1.f });
        Line(o, z, { 0.3f, 0.5f, 1.f, 1.f });
    }

    void DebugDraw::Diamond(const Vec3& center, const float size,
                            const Vec4& color)
    {
        const Vec3 px = center + Vec3(size, 0, 0);
        const Vec3 nx = center - Vec3(size, 0, 0);
        const Vec3 py = center + Vec3(0, size, 0);
        const Vec3 ny = center - Vec3(0, size, 0);
        const Vec3 pz = center + Vec3(0, 0, size);
        const Vec3 nz = center - Vec3(0, 0, size);
        Line(px, py, color);
        Line(py, nx, color);
        Line(nx, ny, color);
        Line(ny, px, color);
        Line(pz, px, color);
        Line(pz, py, color);
        Line(pz, nx, color);
        Line(pz, ny, color);
        Line(nz, px, color);
        Line(nz, py, color);
        Line(nz, nx, color);
        Line(nz, ny, color);
    }

    void DebugDraw::Circle(const Vec3& center, const Vec3& normal,
                           const float radius, const Vec4& color,
                           const std::uint32_t segments)
    {
        if (radius <= 0.f || segments < 3)
            return;

        Vec3 T, B;
        TangentBasis(normal, T, B);
        const auto count = std::max(3u, segments);
        Vec3       prev  = center + T * radius;
        for (std::uint32_t i = 1; i <= count; ++i)
        {
            const auto a =
                TwoPi * static_cast<float>(i) / static_cast<float>(count);
            const auto p =
                center + (T * std::cos(a) + B * std::sin(a)) * radius;
            Line(prev, p, color);
            prev = p;
        }
    }

    void DebugDraw::Sphere(const Vec3& center, const float radius,
                           const Vec4& color, const std::uint32_t segments)
    {
        Circle(center, { 1.f, 0.f, 0.f }, radius, color, segments);
        Circle(center, { 0.f, 1.f, 0.f }, radius, color, segments);
        Circle(center, { 0.f, 0.f, 1.f }, radius, color, segments);
    }

    void DebugDraw::Cone(const Vec3& apex, const Vec3& direction,
                         const float length, const float halfAngleRad,
                         const Vec4& color, const std::uint32_t segments)
    {
        if (length <= 0.f || halfAngleRad <= 0.f)
            return;

        const auto dir  = Normalize(direction);
        const auto base = apex + dir * length;
        const auto r    = std::tan(halfAngleRad) * length;
        Circle(base, dir, r, color, segments);

        Vec3 T, B;
        TangentBasis(dir, T, B);
        const auto spokes = std::max(4u, segments / 4);
        for (std::uint32_t i = 0; i < spokes; ++i)
        {
            const auto a =
                TwoPi * static_cast<float>(i) / static_cast<float>(spokes);
            Line(apex, base + (T * std::cos(a) + B * std::sin(a)) * r, color);
        }
    }

    void DebugDraw::Arrow(const Vec3& from, const Vec3& to, const Vec4& color)
    {
        Line(from, to, color);
        const auto along = to - from;
        const auto len   = Length(along);
        if (len < 1e-4f)
            return;

        const auto dir = along / len;
        Vec3       T, B;
        TangentBasis(dir, T, B);
        const auto hs   = len * 0.12f;
        const auto neck = to - dir * hs;
        const auto w    = hs * 0.35f;
        Line(to, neck + T * w, color);
        Line(to, neck - T * w, color);
        Line(to, neck + B * w, color);
        Line(to, neck - B * w, color);
    }

    void DebugDraw::Rect(const Vec3& center, const Vec3& normal,
                         const Vec3& tangent, const float halfWidth,
                         const float halfHeight, const Vec4& color)
    {
        const auto N = Normalize(normal);
        auto       T = tangent - N * Dot(tangent, N);
        Vec3       B;
        if (Dot(T, T) < 1e-8f)
            TangentBasis(N, T, B);
        else
        {
            T = Normalize(T);
            B = fra::Cross(N, T);
        }
        const auto hw = std::max(halfWidth, 1e-4f);
        const auto hh = std::max(halfHeight, 1e-4f);
        const auto c0 = center + T * hw + B * hh;
        const auto c1 = center - T * hw + B * hh;
        const auto c2 = center - T * hw - B * hh;
        const auto c3 = center + T * hw - B * hh;
        Line(c0, c1, color);
        Line(c1, c2, color);
        Line(c2, c3, color);
        Line(c3, c0, color);
        Arrow(center, center + N * std::min(hw, hh), color);
    }

    void DebugDraw::DrawSkeleton(const Skeleton&  skeleton,
                                 const LocalPose& local,
                                 const Mat4&      modelWorld,
                                 const Vec4&      color)
    {
        const auto global = LocalToGlobal(skeleton, local);
        const auto n      = skeleton.JointCount();
        for (std::uint32_t i = 0; i < n; ++i)
        {
            const auto p = i < skeleton.parents.size() ? skeleton.parents[i]
                                                       : std::int32_t { -1 };
            if (p < 0)
                continue;
            const Vec3 a =
                Vec3((modelWorld * global[static_cast<std::uint32_t>(p)])[3]);
            const Vec3 b = Vec3((modelWorld * global[i])[3]);
            Line(a, b, color);
        }
    }

    void DebugDraw::DrawLookRay(const Skeleton&  skeleton,
                                const LocalPose& local, const Mat4& modelWorld,
                                const std::uint32_t joint,
                                const Vec3& targetWorld, const Vec4& color)
    {
        if (joint >= skeleton.JointCount())
            return;
        const auto global = LocalToGlobal(skeleton, local);
        const Vec3 eye    = Vec3((modelWorld * global[joint])[3]);
        Line(eye, targetWorld, color);
        Cross(targetWorld, 0.08f, color);
    }

    void DebugDraw::DrawTwoBoneIk(
        const Skeleton& skeleton, const LocalPose& local,
        const Mat4& modelWorld, const std::uint32_t root,
        const std::uint32_t mid, const std::uint32_t tip,
        const Vec3& targetWorld, const Vec3& poleWorld, const Vec4& chainColor,
        const Vec4& targetColor)
    {
        const auto n = skeleton.JointCount();
        if (root >= n || mid >= n || tip >= n)
            return;
        const auto global = LocalToGlobal(skeleton, local);
        const Vec3 r      = Vec3((modelWorld * global[root])[3]);
        const Vec3 m      = Vec3((modelWorld * global[mid])[3]);
        const Vec3 t      = Vec3((modelWorld * global[tip])[3]);
        Line(r, m, chainColor);
        Line(m, t, chainColor);
        Line(r, poleWorld,
             { targetColor.x, targetColor.y, targetColor.z, 0.5f });
        Diamond(targetWorld, 0.06f, targetColor);
        Cross(poleWorld, 0.05f, { 1.f, 1.f, 0.2f, 1.f });
    }

} // namespace FREYA_NAMESPACE
