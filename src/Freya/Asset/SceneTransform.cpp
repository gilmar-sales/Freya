#include "Freya/Asset/SceneTransform.hpp"

#include <algorithm>
#include <cmath>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    Mat4 SceneTransform::ToMatrix() const
    {
        return Translate(Mat4(1.f), position) * ToMat4(rotation) *
               Scale(Mat4(1.f), scale);
    }

    SceneTransform SceneTransform::FromMatrix(const Mat4& m)
    {
        SceneTransform t;
        t.position = Vec3(m[3]);
        t.scale =
            Vec3(Length(Vec3(m[0])), Length(Vec3(m[1])), Length(Vec3(m[2])));
        // A quaternion cannot hold a reflection: keep it as a negative x
        // scale, which leaves a proper rotation behind.
        if (Dot(Cross(Vec3(m[0]), Vec3(m[1])), Vec3(m[2])) < 0.0f)
            t.scale.x = -t.scale.x;
        const float sx = t.scale.x < 0.0f ? std::min(t.scale.x, -1e-8f)
                                          : std::max(t.scale.x, 1e-8f);
        const Mat3  rotMat(Vec3(m[0]) / sx,
                           Vec3(m[1]) / std::max(t.scale.y, 1e-8f),
                           Vec3(m[2]) / std::max(t.scale.z, 1e-8f));
        t.rotation = Normalize(ToQuat(rotMat));
        return t;
    }

} // namespace FREYA_NAMESPACE
