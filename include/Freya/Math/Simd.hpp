#pragma once

#include "Freya/Config.hpp"
#include "Freya/Math/Vec4.hpp"

#include <bit>
#include <simd>

namespace FREYA_NAMESPACE::detail
{
    using Float4 = std::simd::vec<float, 4>;

    [[nodiscard]] inline Float4 Load(const Vec4& v) noexcept
    {
        return std::bit_cast<Float4>(v);
    }

    [[nodiscard]] inline Vec4 Store(const Float4& v) noexcept
    {
        return std::bit_cast<Vec4>(v);
    }

    template <int I0, int I1, int I2, int I3>
    [[nodiscard]] inline Float4 Shuffle(const Float4& v) noexcept
    {
        return std::simd::permute(v, [](int i) {
            constexpr int map[] { I0, I1, I2, I3 };
            return map[i];
        });
    }

    template <int I0, int I1, int I2, int I3>
    [[nodiscard]] inline Float4 Shuffle2(const Float4& a,
                                         const Float4& b) noexcept
    {
        return std::simd::permute<4>(std::simd::cat(a, b), [](int i) {
            constexpr int map[] { I0, I1, I2, I3 };
            return map[i];
        });
    }

    inline void Transpose4(Float4& r0, Float4& r1, Float4& r2,
                           Float4& r3) noexcept
    {
        const Float4 t0 = Shuffle2<0, 4, 1, 5>(r0, r1);
        const Float4 t1 = Shuffle2<2, 6, 3, 7>(r0, r1);
        const Float4 t2 = Shuffle2<0, 4, 1, 5>(r2, r3);
        const Float4 t3 = Shuffle2<2, 6, 3, 7>(r2, r3);
        r0              = Shuffle2<0, 1, 4, 5>(t0, t2);
        r1              = Shuffle2<2, 3, 6, 7>(t0, t2);
        r2              = Shuffle2<0, 1, 4, 5>(t1, t3);
        r3              = Shuffle2<2, 3, 6, 7>(t1, t3);
    }
} // namespace FREYA_NAMESPACE::detail
