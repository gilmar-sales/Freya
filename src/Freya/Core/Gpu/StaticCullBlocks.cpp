#include "Freya/Core/Gpu/StaticCullBlocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#if defined(__SSE2__)
    #include <emmintrin.h>
#endif

namespace FREYA_NAMESPACE
{
    namespace
    {
        /// Stands in for "bounds unknown": every plane test passes.
        constexpr float kUnbounded = 1e30f;

        /// Inward plane, not normalised: the AABB test scales both sides.
        struct CullPlane
        {
            float nx, ny, nz, d;
        };

        std::array<CullPlane, 6> FrustumPlanes(const Mat4& m)
        {
            const auto row = [&](const int i) {
                return Vec4 { m[0][i], m[1][i], m[2][i], m[3][i] };
            };
            const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
            const auto make = [](const Vec4& v) {
                return CullPlane { v.x, v.y, v.z, v.w };
            };
            // Depth is 0..1, so r2 and r3 - r2 hold with and without
            // reverse-Z.
            return { make(r3 + r0), make(r3 - r0), make(r3 + r1),
                     make(r3 - r1), make(r2),      make(r3 - r2) };
        }

        Aabb WorldBounds(const SceneInstance&        instance,
                         const SceneTransform&       transform,
                         const std::span<const Aabb> meshBounds)
        {
            if (instance.meshId >= meshBounds.size())
                return { Vec3 { -kUnbounded }, Vec3 { kUnbounded } };
            return Transformed(meshBounds[instance.meshId],
                               transform.ToMatrix());
        }

        /// Spreads the low 10 bits of v, two zero bits between each.
        std::uint32_t Spread(std::uint32_t v)
        {
            v &= 0x3FFu;
            v = (v | (v << 16)) & 0x030000FFu;
            v = (v | (v << 8)) & 0x0300F00Fu;
            v = (v | (v << 4)) & 0x030C30C3u;
            v = (v | (v << 2)) & 0x09249249u;
            return v;
        }
    } // namespace

    void StaticCullBlocks::Build(
        const std::span<const SceneInstance>  instances,
        const std::span<const SceneTransform> transforms,
        const std::span<const Aabb>           meshBounds)
    {
        const auto slots = std::min(instances.size(), transforms.size());

        auto positions = Aabb::Empty();
        for (std::size_t i = 0; i < slots; ++i)
        {
            if (!HasFlag(instances[i].flags, SceneInstanceFlags::Hidden))
                positions.Expand(transforms[i].position);
        }

        // Morton code in the high half, slot in the low half.
        std::vector<std::uint64_t> keys;
        keys.reserve(slots);
        const Vec3 size  = positions.max - positions.min;
        const auto cells = [](const float p, const float lo, const float len) {
            const float t = len > 0.0f ? (p - lo) / len : 0.0f;
            return static_cast<std::uint32_t>(
                std::clamp(t, 0.0f, 1.0f) * 1023.0f);
        };
        for (std::size_t i = 0; i < slots; ++i)
        {
            if (HasFlag(instances[i].flags, SceneInstanceFlags::Hidden))
                continue;
            const auto& p = transforms[i].position;
            const auto  code =
                Spread(cells(p.x, positions.min.x, size.x)) |
                (Spread(cells(p.y, positions.min.y, size.y)) << 1) |
                (Spread(cells(p.z, positions.min.z, size.z)) << 2);
            keys.push_back((static_cast<std::uint64_t>(code) << 32) | i);
        }
        std::ranges::sort(keys);

        mOrder.resize(keys.size());
        for (std::size_t i = 0; i < keys.size(); ++i)
            mOrder[i] = static_cast<std::uint32_t>(keys[i]);

        mBlockCount = (InstanceCount() + kBlockSize - 1) / kBlockSize;
        mLanes.assign((mBlockCount + 3) / 4, Lanes {});
        for (std::uint32_t block = 0; block < mBlockCount; ++block)
        {
            const auto first = block * kBlockSize;
            const auto last  = std::min(first + kBlockSize, InstanceCount());
            auto       box   = Aabb::Empty();
            for (auto i = first; i < last; ++i)
            {
                const auto slot = mOrder[i];
                box.Expand(
                    WorldBounds(instances[slot], transforms[slot], meshBounds));
            }
            const Vec3 c = box.Center();
            // Margin for the rounding between this transform and the GPU's.
            const Vec3 e = box.Extents() * 1.001f + Vec3 { 1e-3f };

            auto&      lanes = mLanes[block / 4];
            const auto lane  = block % 4;
            lanes.cx[lane]   = c.x;
            lanes.cy[lane]   = c.y;
            lanes.cz[lane]   = c.z;
            lanes.ex[lane]   = e.x;
            lanes.ey[lane]   = e.y;
            lanes.ez[lane]   = e.z;
        }
    }

    std::uint32_t StaticCullBlocks::Cull(const Mat4&    viewProj,
                                         std::uint32_t* outIds,
                                         std::uint32_t& visibleBlocks) const
    {
        const auto    planes  = FrustumPlanes(viewProj);
        std::uint32_t written = 0;
        visibleBlocks         = 0;

        for (std::size_t group = 0; group < mLanes.size(); ++group)
        {
            const auto& l = mLanes[group];
            // Bit i set: block group * 4 + i is inside every plane.
            int mask = 0xF;
#if defined(__SSE2__)
            const __m128 cx = _mm_load_ps(l.cx), cy = _mm_load_ps(l.cy),
                         cz = _mm_load_ps(l.cz), ex = _mm_load_ps(l.ex),
                         ey = _mm_load_ps(l.ey), ez = _mm_load_ps(l.ez);
            const __m128 sign = _mm_set1_ps(-0.0f);
            for (const auto& p : planes)
            {
                const __m128 nx = _mm_set1_ps(p.nx), ny = _mm_set1_ps(p.ny),
                             nz       = _mm_set1_ps(p.nz);
                __m128       distance = _mm_set1_ps(p.d);
                distance = _mm_add_ps(distance, _mm_mul_ps(cx, nx));
                distance = _mm_add_ps(distance, _mm_mul_ps(cy, ny));
                distance = _mm_add_ps(distance, _mm_mul_ps(cz, nz));
                distance = _mm_add_ps(distance,
                                      _mm_mul_ps(ex, _mm_andnot_ps(sign, nx)));
                distance = _mm_add_ps(distance,
                                      _mm_mul_ps(ey, _mm_andnot_ps(sign, ny)));
                distance = _mm_add_ps(distance,
                                      _mm_mul_ps(ez, _mm_andnot_ps(sign, nz)));
                mask &=
                    _mm_movemask_ps(_mm_cmpge_ps(distance, _mm_setzero_ps()));
            }
#else
            for (const auto& p : planes)
            {
                for (int i = 0; i < 4; ++i)
                {
                    const float distance =
                        p.d + l.cx[i] * p.nx + l.cy[i] * p.ny + l.cz[i] * p.nz +
                        l.ex[i] * std::abs(p.nx) + l.ey[i] * std::abs(p.ny) +
                        l.ez[i] * std::abs(p.nz);
                    if (!(distance >= 0.0f))
                        mask &= ~(1 << i);
                }
            }
#endif
            for (std::uint32_t i = 0; i < 4; ++i)
            {
                const auto block = static_cast<std::uint32_t>(group) * 4 + i;
                if (block >= mBlockCount || (mask & (1 << i)) == 0)
                    continue;
                const auto first = block * kBlockSize;
                const auto count =
                    std::min(kBlockSize, InstanceCount() - first);
                std::copy_n(mOrder.data() + first, count, outIds + written);
                written += count;
                ++visibleBlocks;
            }
        }
        return written;
    }

} // namespace FREYA_NAMESPACE
