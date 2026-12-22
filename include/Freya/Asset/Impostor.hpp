#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Math.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Which view directions an octahedral impostor covers.
     */
    enum class ImpostorMode : std::uint8_t
    {
        /// Upper half only (+Y up). Twice the angular density; for objects
        /// standing on the ground.
        Hemisphere,
        /// Every direction; for objects seen from below too.
        Sphere,
    };

    namespace detail
    {
        inline float ImpostorSign(const float v)
        {
            return v >= 0.0f ? 1.0f : -1.0f;
        }
    } // namespace detail

    /**
     * @brief Unit direction (object centre to camera) to atlas space [0,1]^2.
     *
     * Y is up. In hemisphere mode directions below the horizon are clamped
     * to it.
     */
    inline Vec2 ImpostorEncodeDirection(const Vec3&        direction,
                                        const ImpostorMode mode)
    {
        float x = direction.x;
        float y = direction.y;
        float z = direction.z;
        if (mode == ImpostorMode::Hemisphere)
            y = std::max(y, 0.0f);

        const float norm = std::abs(x) + std::abs(y) + std::abs(z);
        if (norm <= 0.0f)
            return Vec2(0.5f, 0.5f);
        x /= norm;
        y /= norm;
        z /= norm;

        float u = x;
        float v = z;
        if (mode == ImpostorMode::Hemisphere)
        {
            // The upper half is a diamond; rotate it 45 degrees to fill the
            // square.
            u = x + z;
            v = z - x;
        }
        else if (y < 0.0f)
        {
            u = (1.0f - std::abs(z)) * detail::ImpostorSign(x);
            v = (1.0f - std::abs(x)) * detail::ImpostorSign(z);
        }
        return Vec2(u * 0.5f + 0.5f, v * 0.5f + 0.5f);
    }

    /**
     * @brief Inverse of ImpostorEncodeDirection.
     */
    inline Vec3 ImpostorDecodeDirection(const Vec2& uv, const ImpostorMode mode)
    {
        const float u = uv.x * 2.0f - 1.0f;
        const float v = uv.y * 2.0f - 1.0f;

        if (mode == ImpostorMode::Hemisphere)
        {
            const float x = (u - v) * 0.5f;
            const float z = (u + v) * 0.5f;
            const float y = std::max(0.0f, 1.0f - std::abs(x) - std::abs(z));
            return Normalize(Vec3(x, y, z));
        }

        float       x = u;
        float       z = v;
        const float y = 1.0f - std::abs(u) - std::abs(v);
        if (y < 0.0f)
        {
            x = (1.0f - std::abs(v)) * detail::ImpostorSign(u);
            z = (1.0f - std::abs(u)) * detail::ImpostorSign(v);
        }
        return Normalize(Vec3(x, y, z));
    }

    /**
     * @brief View direction of frame (column, row) in a gridSize^2 atlas.
     *
     * Frames sit on the grid vertices, so the border frames lie exactly on
     * the edges of the octahedral square and any direction falls between
     * baked frames.
     */
    inline Vec3 ImpostorFrameDirection(
        const std::uint32_t column, const std::uint32_t row,
        const std::uint32_t gridSize, const ImpostorMode mode)
    {
        const float last = static_cast<float>(std::max(gridSize, 2u) - 1u);
        return ImpostorDecodeDirection(Vec2(static_cast<float>(column) / last,
                                            static_cast<float>(row) / last),
                                       mode);
    }

    /**
     * @brief Image axes of the frame looking along -direction.
     *
     * `right` follows +u and `up` follows -v. The baker and any shader that
     * reprojects into a frame must use this same basis.
     */
    struct ImpostorBasis
    {
        Vec3 right;
        Vec3 up;
    };

    inline ImpostorBasis ImpostorFrameBasis(const Vec3& direction)
    {
        const Vec3 reference =
            std::abs(direction.y) > 0.999f ? Vec3(0.0f, 0.0f, -1.0f)
                                           : Vec3(0.0f, 1.0f, 0.0f);
        const Vec3 right = Normalize(Cross(reference, direction));
        return ImpostorBasis { .right = right, .up = Cross(direction, right) };
    }

    /**
     * @brief Baked impostor maps, registered in the TexturePool.
     *
     * All three are gridSize * frameSize square, RGBA8 (unorm), with a mip
     * chain that never mixes neighbouring frames.
     *
     * - albedo: RGB base colour (sRGB encoded), A coverage.
     * - normalDepth: RGB object-space normal (n * 0.5 + 0.5), A depth along
     *   the frame direction: 0 at center + direction * radius, 1 at
     *   center - direction * radius.
     * - material: R roughness, G metalness, B ambient occlusion.
     *
     * The atlas does not own its textures; release them with
     * TexturePool::Destroy.
     */
    struct ImpostorAtlas
    {
        TextureHandle albedo {};
        TextureHandle normalDepth {};
        TextureHandle material {};

        ImpostorMode  mode      = ImpostorMode::Hemisphere;
        std::uint32_t gridSize  = 0;
        std::uint32_t frameSize = 0;
        std::uint32_t mipLevels = 0;

        /// Object-space bounding sphere of the baked parts.
        Vec3  center { 0.0f };
        float radius = 0.0f;
        /// Half width of a frame in object units (radius plus a one texel
        /// border): the half size of the quad that shows it.
        float frameHalfExtent = 0.0f;
    };

} // namespace FREYA_NAMESPACE
