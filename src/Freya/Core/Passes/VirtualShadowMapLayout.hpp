#pragma once

#include "Freya/Config.hpp"

#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

// GPU layout of the virtual shadow map, free of Vulkan headers so unit
// tests can check it against Shaders/Include/vsm.inc.

namespace FREYA_NAMESPACE
{
    /// Virtual shadow map layout. Must match Shaders/Include/vsm.inc.
    constexpr std::uint32_t kVsmPageSize      = 128;
    constexpr std::uint32_t kVsmPagesPerAxis  = 64;
    constexpr std::uint32_t kVsmPagesPerLevel = kVsmPagesPerAxis *
                                                kVsmPagesPerAxis;
    constexpr std::uint32_t kVsmVirtualSize = kVsmPageSize * kVsmPagesPerAxis;
    constexpr std::uint32_t kVsmLevelCount  = 12;
    constexpr std::uint32_t kVsmTotalEntries =
        kVsmLevelCount * kVsmPagesPerLevel;
    /// Physical pages per row of the pool texture.
    constexpr std::uint32_t kVsmPoolPagesPerRow = 64;
    /// World width covered by clipmap level 0; level k covers 2^k times it.
    constexpr float kVsmFirstLevelWidth = 8.0f;

    struct VsmLevelGpu
    {
        glm::vec4  origin {};     ///< xy window origin, z texel, w page size
        glm::ivec4 originPage {}; ///< xy absolute page of the origin
    };

    struct alignas(256) VsmUniformBuffer
    {
        glm::mat4   lightView { 1.0f };
        glm::mat4   invViewProj { 1.0f };
        glm::vec4   lightDir {};  ///< xyz light travel direction, w enabled
        glm::vec4   cameraPos {}; ///< xyz camera, w pixel size per meter
        glm::uvec4  info {};    ///< frame, pages per row, light id, reverseZ
        glm::uvec4  extent {};  ///< render w/h, instance count, max draws
        glm::vec4   bias {};    ///< normal, depth, slope bias; min vis
        glm::uvec4  control {}; ///< reset, pool page count
        VsmLevelGpu levels[kVsmLevelCount] {};
    };

    static_assert(offsetof(VsmUniformBuffer, lightDir) == 128);
    static_assert(offsetof(VsmUniformBuffer, control) == 208);
    static_assert(offsetof(VsmUniformBuffer, levels) == 224);
    static_assert(sizeof(VsmLevelGpu) == 32);

} // namespace FREYA_NAMESPACE
