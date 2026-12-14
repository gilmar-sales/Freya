#pragma once

#include "Freya/Config.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    /// Faces of a cube map in Vulkan layer order.
    inline constexpr std::uint32_t kCubeFaceCount = 6;

    /// A texel position on a cube map: face index and (u, v) in [0, 1],
    /// with v = 0 at the first row of the face (Vulkan image convention).
    struct CubeTexel
    {
        std::uint32_t face = 0;
        float         u    = 0.0f;
        float         v    = 0.0f;
    };

    /**
     * @brief Unit direction through the centre of texel (u, v) of a face.
     *
     * Uses the face table of the Vulkan spec (sections "Cube Map Face
     * Selection" and "Cube Map Edge Handling"), so that a CPU bake indexed
     * by this function is read back by `texture(samplerCube, dir)` at the
     * same texel. Faces: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
     */
    inline glm::vec3 CubeFaceDirection(std::uint32_t face, float u, float v)
    {
        const float sc = 2.0f * u - 1.0f;
        const float tc = 2.0f * v - 1.0f;
        glm::vec3   d {};
        switch (face)
        {
            case 0:
                d = { 1.0f, -tc, -sc };
                break;
            case 1:
                d = { -1.0f, -tc, sc };
                break;
            case 2:
                d = { sc, 1.0f, tc };
                break;
            case 3:
                d = { sc, -1.0f, -tc };
                break;
            case 4:
                d = { sc, -tc, 1.0f };
                break;
            default:
                d = { -sc, -tc, -1.0f };
                break;
        }
        return glm::normalize(d);
    }

    /**
     * @brief Face and (u, v) hit by a direction (major-axis rule).
     *
     * Inverse of CubeFaceDirection for any non-zero `dir`; the length of
     * `dir` does not matter.
     */
    inline CubeTexel DirectionToCubeTexel(const glm::vec3& dir)
    {
        const glm::vec3 a  = glm::abs(dir);
        float           sc = 0.0f;
        float           tc = 0.0f;
        float           ma = 0.0f;
        CubeTexel       out;

        if (a.x >= a.y && a.x >= a.z)
        {
            ma = a.x;
            if (dir.x > 0.0f)
            {
                out.face = 0;
                sc       = -dir.z;
                tc       = -dir.y;
            }
            else
            {
                out.face = 1;
                sc       = dir.z;
                tc       = -dir.y;
            }
        }
        else if (a.y >= a.z)
        {
            ma = a.y;
            if (dir.y > 0.0f)
            {
                out.face = 2;
                sc       = dir.x;
                tc       = dir.z;
            }
            else
            {
                out.face = 3;
                sc       = dir.x;
                tc       = -dir.z;
            }
        }
        else
        {
            ma = a.z;
            if (dir.z > 0.0f)
            {
                out.face = 4;
                sc       = dir.x;
                tc       = -dir.y;
            }
            else
            {
                out.face = 5;
                sc       = -dir.x;
                tc       = -dir.y;
            }
        }

        out.u = 0.5f * (sc / ma + 1.0f);
        out.v = 0.5f * (tc / ma + 1.0f);
        return out;
    }

    /// Floats in a packed cube mip chain: every mip holds six square faces
    /// of RGBA32F texels, mip 0 being `faceSize`×`faceSize`.
    inline std::size_t CubeMipChainFloatCount(int faceSize, int mipCount)
    {
        std::size_t total = 0;
        for (int mip = 0; mip < mipCount; ++mip)
        {
            const int side = std::max(1, faceSize >> mip);
            total += static_cast<std::size_t>(side) * side * 4 * kCubeFaceCount;
        }
        return total;
    }

} // namespace FREYA_NAMESPACE
