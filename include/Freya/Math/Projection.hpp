#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Mat4.hpp"

#include <cmath>

/**
 * Right-handed, clip-space depth in [0, 1] (Vulkan). Y is NOT flipped; callers
 * that need Vulkan's down-pointing Y negate [1][1] themselves, exactly as they
 * did with glm. Pass near > far for reverse-Z.
 */
namespace FREYA_NAMESPACE
{
    [[nodiscard]] inline Mat4 Perspective(
        float fovyRadians, float aspect, float zNear, float zFar) noexcept
    {
        const float tanHalf = std::tan(fovyRadians * 0.5f);
        Mat4        r { 0.0f };
        r[0][0] = 1.0f / (aspect * tanHalf);
        r[1][1] = 1.0f / tanHalf;
        r[2][2] = zFar / (zNear - zFar);
        r[2][3] = -1.0f;
        r[3][2] = -(zFar * zNear) / (zFar - zNear);
        return r;
    }

    [[nodiscard]] constexpr Mat4 Ortho(float left,
                                       float right,
                                       float bottom,
                                       float top,
                                       float zNear,
                                       float zFar) noexcept
    {
        Mat4 r  = Mat4::Identity();
        r[0][0] = 2.0f / (right - left);
        r[1][1] = 2.0f / (top - bottom);
        r[2][2] = -1.0f / (zFar - zNear);
        r[3][0] = -(right + left) / (right - left);
        r[3][1] = -(top + bottom) / (top - bottom);
        r[3][2] = -zNear / (zFar - zNear);
        return r;
    }

} // namespace FREYA_NAMESPACE
