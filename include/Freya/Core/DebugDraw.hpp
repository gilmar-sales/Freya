#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/Pose.hpp"
#include "Freya/Asset/Skeleton.hpp"
#include "Freya/Core/Flags.hpp"

#include <cstdint>
#include <span>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    enum class DebugDrawFlags : std::uint32_t
    {
        None    = 0,
        Enabled = 1u
    };

    struct DebugDrawVertex
    {
        Vec3 position;
        Vec4 color;
    };

    /**
     * @brief CPU line queue for the DebugDrawPass overlay.
     *
     * Cleared each BeginFrame. Apps push world-space lines before EndFrame.
     */
    class FRA_API DebugDraw
    {
      public:
        static constexpr std::uint32_t kDefaultMaxVertices = 1u << 18; // 256K

        explicit DebugDraw(std::uint32_t maxVertices = kDefaultMaxVertices);

        void Clear();

        [[nodiscard]] bool Empty() const { return mVerts.empty(); }
        [[nodiscard]] std::span<const DebugDrawVertex> Vertices() const
        {
            return mVerts;
        }
        [[nodiscard]] std::uint32_t MaxVertices() const { return mMaxVertices; }

        void Line(const Vec3& a, const Vec3& b, const Vec4& color);
        void Cross(const Vec3& center, float size, const Vec4& color);
        void Axes(const Mat4& transform, float size);
        void Diamond(const Vec3& center, float size, const Vec4& color);

        void Circle(const Vec3& center, const Vec3& normal, float radius,
                    const Vec4& color, std::uint32_t segments = 28);
        void Sphere(const Vec3& center, float radius, const Vec4& color,
                    std::uint32_t segments = 24);
        void Cone(const Vec3& apex, const Vec3& direction, float length,
                  float halfAngleRad, const Vec4& color,
                  std::uint32_t segments = 20);
        void Arrow(const Vec3& from, const Vec3& to, const Vec4& color);
        void Rect(const Vec3& center, const Vec3& normal, const Vec3& tangent,
                  float halfWidth, float halfHeight, const Vec4& color);

        /**
         * @brief Draw skeleton bones from a local pose (parent→child segments).
         */
        void DrawSkeleton(const ::FREYA_NAMESPACE::Skeleton& skeleton,
                          const LocalPose& local, const Mat4& modelWorld,
                          const Vec4& color);

        /**
         * @brief Line from joint world position toward a look target.
         */
        void DrawLookRay(const ::FREYA_NAMESPACE::Skeleton& skeleton,
                         const LocalPose& local, const Mat4& modelWorld,
                         std::uint32_t joint, const Vec3& targetWorld,
                         const Vec4& color);

        /**
         * @brief Visualize a two-bone IK chain + tip target + pole.
         */
        void DrawTwoBoneIk(
            const ::FREYA_NAMESPACE::Skeleton& skeleton, const LocalPose& local,
            const Mat4& modelWorld, std::uint32_t root, std::uint32_t mid,
            std::uint32_t tip, const Vec3& targetWorld, const Vec3& poleWorld,
            const Vec4& chainColor, const Vec4& targetColor);

      private:
        bool pushVertex(const DebugDrawVertex& v);

        std::uint32_t                mMaxVertices = kDefaultMaxVertices;
        std::vector<DebugDrawVertex> mVerts;
    };

} // namespace FREYA_NAMESPACE
