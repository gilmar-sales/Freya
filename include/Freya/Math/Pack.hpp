#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Vec2.hpp"

#include <bit>
#include <cstdint>
#include <stdfloat>

namespace FREYA_NAMESPACE
{
    [[nodiscard]] inline std::uint16_t PackHalf(float v) noexcept
    {
        return std::bit_cast<std::uint16_t>(static_cast<std::float16_t>(v));
    }

    [[nodiscard]] inline float UnpackHalf(std::uint16_t h) noexcept
    {
        return static_cast<float>(std::bit_cast<std::float16_t>(h));
    }

    /** @brief x in the low 16 bits, y in the high 16 (GLSL packHalf2x16). */
    [[nodiscard]] inline std::uint32_t PackHalf2x16(const Vec2& v) noexcept
    {
        return std::uint32_t(PackHalf(v.x)) |
               (std::uint32_t(PackHalf(v.y)) << 16);
    }

    [[nodiscard]] inline Vec2 UnpackHalf2x16(std::uint32_t p) noexcept
    {
        return { UnpackHalf(std::uint16_t(p & 0xFFFF)),
                 UnpackHalf(std::uint16_t(p >> 16)) };
    }

} // namespace FREYA_NAMESPACE
