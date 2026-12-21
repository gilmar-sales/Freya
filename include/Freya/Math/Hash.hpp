#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Vec2.hpp"
#include "Freya/Math/Vec3.hpp"
#include "Freya/Math/Vec4.hpp"

#include <cstddef>
#include <functional>

namespace FREYA_NAMESPACE::detail
{
    inline void HashCombine(std::size_t& seed, std::size_t h) noexcept
    {
        seed ^= h + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
    }
} // namespace FREYA_NAMESPACE::detail

template <typename T>
struct std::hash<FREYA_NAMESPACE::TVec2<T>>
{
    std::size_t operator()(const FREYA_NAMESPACE::TVec2<T>& v) const noexcept
    {
        std::size_t s = std::hash<T> {}(v.x);
        FREYA_NAMESPACE::detail::HashCombine(s, std::hash<T> {}(v.y));
        return s;
    }
};

template <typename T>
struct std::hash<FREYA_NAMESPACE::TVec3<T>>
{
    std::size_t operator()(const FREYA_NAMESPACE::TVec3<T>& v) const noexcept
    {
        std::size_t s = std::hash<T> {}(v.x);
        FREYA_NAMESPACE::detail::HashCombine(s, std::hash<T> {}(v.y));
        FREYA_NAMESPACE::detail::HashCombine(s, std::hash<T> {}(v.z));
        return s;
    }
};

template <typename T>
struct std::hash<FREYA_NAMESPACE::TVec4<T>>
{
    std::size_t operator()(const FREYA_NAMESPACE::TVec4<T>& v) const noexcept
    {
        std::size_t s = std::hash<T> {}(v.x);
        FREYA_NAMESPACE::detail::HashCombine(s, std::hash<T> {}(v.y));
        FREYA_NAMESPACE::detail::HashCombine(s, std::hash<T> {}(v.z));
        FREYA_NAMESPACE::detail::HashCombine(s, std::hash<T> {}(v.w));
        return s;
    }
};
