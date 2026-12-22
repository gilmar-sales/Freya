#pragma once

#include "Freya/Config.hpp"
#include "Freya/Core/Limits.hpp"

#include <cstddef>
#include <cstdint>

#include "Freya/Math/Math.hpp"
// GPU layout of the virtual shadow map, free of Vulkan headers so unit
// tests can check it against Shaders/Include/vsm.inc.

namespace FREYA_NAMESPACE
{
    /// Texels per page side. Must match Shaders/Include/vsm.inc.
    constexpr std::uint32_t kVsmPageSize = 128;
    /// The raster viewport: the largest level's virtual size.
    constexpr std::uint32_t kVsmRasterSize = 8192;

    // --- Directional light: camera-centered clipmap levels ---
    constexpr std::uint32_t kVsmPagesPerAxis = 64;
    constexpr std::uint32_t kVsmPagesPerLevel =
        kVsmPagesPerAxis * kVsmPagesPerAxis;
    constexpr std::uint32_t kVsmVirtualSize = kVsmPageSize * kVsmPagesPerAxis;
    constexpr std::uint32_t kVsmLevelCount  = 12;
    /// World width covered by clipmap level 0; level k covers 2^k times it.
    constexpr float kVsmFirstLevelWidth = 8.0f;

    // --- Spot / point lights: one perspective view per spot, six per
    // point (cube faces), each a mip chain of page grids ---
    constexpr std::uint32_t kVsmLocalPagesPerAxis = 32; ///< mip 0
    constexpr std::uint32_t kVsmLocalMips         = 6;  ///< 32 .. 1 pages
    constexpr std::uint32_t kVsmMaxLocalViews     = 64;

    [[nodiscard]] constexpr std::uint32_t VsmLocalViewEntries()
    {
        std::uint32_t total = 0;
        for (std::uint32_t mip = 0; mip < kVsmLocalMips; ++mip)
        {
            const auto pages = kVsmLocalPagesPerAxis >> mip;
            total += pages * pages;
        }
        return total;
    }

    constexpr std::uint32_t kVsmLocalViewEntries = VsmLocalViewEntries();

    /// Levels: [0, kVsmLevelCount) directional clipmap, then local view v
    /// mip m at kVsmLevelCount + v * kVsmLocalMips + m.
    constexpr std::uint32_t kVsmMaxLevels =
        kVsmLevelCount + kVsmMaxLocalViews * kVsmLocalMips;
    constexpr std::uint32_t kVsmDirectionalEntries =
        kVsmLevelCount * kVsmPagesPerLevel;
    constexpr std::uint32_t kVsmTotalEntries =
        kVsmDirectionalEntries + kVsmMaxLocalViews * kVsmLocalViewEntries;

    [[nodiscard]] constexpr std::uint32_t VsmEntryCount(std::uint32_t views)
    {
        return kVsmDirectionalEntries + views * kVsmLocalViewEntries;
    }

    /// Physical pages per row of the pool texture.
    constexpr std::uint32_t kVsmPoolPagesPerRow = 64;

    /// No local views for a light (vsmLightViews entry).
    constexpr std::uint32_t kVsmNoView = 0xFFFFFFFFu;

    /// One bit per slot. A point light must occupy six consecutive slots.
    struct VsmViewSlots
    {
        std::uint64_t occupied = 0;

        [[nodiscard]] constexpr std::uint32_t Find(std::uint32_t count,
                                                   std::uint32_t limit) const
        {
            const auto mask = (std::uint64_t { 1 } << count) - 1;
            for (std::uint32_t base = 0; base + count <= limit; ++base)
                if ((occupied & (mask << base)) == 0)
                    return base;
            return kVsmNoView;
        }

        constexpr void Reserve(std::uint32_t base, std::uint32_t count)
        {
            occupied |= ((std::uint64_t { 1 } << count) - 1) << base;
        }
    };
    static_assert(kVsmMaxLocalViews == 64);

    /// Level types (VsmLevelGpu::info.z).
    constexpr std::int32_t kVsmLevelDirectional = 0;
    constexpr std::int32_t kVsmLevelLocal       = 1;

    /// Level flags (VsmLevelGpu::info.w).
    constexpr std::int32_t kVsmLevelReset    = 1; ///< drop cached pages
    constexpr std::int32_t kVsmLevelInactive = 2; ///< unused local view

    /// One level (std430). Mirrors VsmLevel in vsm.inc.
    struct VsmLevelGpu
    {
        /// World -> clip of the level's whole virtual area.
        Mat4 viewProj { 1.0f };
        /// Directional: xy window origin (light space), z texel size,
        /// w page size. Local: xyz light position, w range.
        Vec4 origin {};
        /// Directional: xy absolute page of the window origin.
        IVec4 originPage {};
        /// x pages per axis, y first page-table entry, z type, w flags.
        IVec4 info {};
        /// Local: xyz view forward, w tan(half fov).
        Vec4 axis {};
    };

    static_assert(sizeof(VsmLevelGpu) == 128);

    struct alignas(256) VsmUniformBuffer
    {
        Mat4  lightView { 1.0f };
        Mat4  invViewProj { 1.0f };
        Vec4  lightDir {};  ///< xyz light travel direction, w enabled
        Vec4  cameraPos {}; ///< xyz camera, w pixel size per meter
        UVec4 info {};      ///< frame, pages per row, sun id, reverseZ
        UVec4 extent {};    ///< render w/h, instance count, max draws
        Vec4  bias {};      ///< normal, depth, slope bias; min vis
        UVec4 control {};   ///< reset, pool pages, tiles per row, filter
        /// x local-light texel scale vs. the sun's (2 = half resolution),
        /// y mesh LOD0 diameter, z LOD step. Caster diameters are measured
        /// in shadow texels of the level drawn.
        Vec4 lod {};
        /// Entries, occupied slots (low/high), view limit.
        UVec4 limits {};
    };

    static_assert(offsetof(VsmUniformBuffer, lightDir) == 128);
    static_assert(offsetof(VsmUniformBuffer, control) == 208);
    static_assert(offsetof(VsmUniformBuffer, lod) == 224);
    static_assert(offsetof(VsmUniformBuffer, limits) == 240);
    static_assert(sizeof(VsmUniformBuffer) == 256);

} // namespace FREYA_NAMESPACE
