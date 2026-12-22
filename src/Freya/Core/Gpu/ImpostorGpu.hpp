#pragma once

/**
 * @file ImpostorGpu.hpp
 * @brief GPU layouts shared by the impostor cull and draw. Internal.
 */

#include "Freya/Math/Math.hpp"

#include <vulkan/vulkan.hpp>

#include <array>
#include <cstdint>

namespace FREYA_NAMESPACE
{
    inline constexpr std::uint32_t kMaxImpostors = 256;

    /// Bit of CullPushConstants::cullMode that lets a view use impostors.
    inline constexpr std::uint32_t kCullImpostorsBit = 0x100u;

    /// Table entry (std430), see Shaders/Include/impostor.inc.
    struct ImpostorInfo
    {
        Vec4  aabbMin;  ///< object bounds, w = switch size in pixels
        Vec4  aabbMax;  ///< object bounds, w = frame half extent
        Vec4  sphere;   ///< xyz centre, w radius
        UVec4 textures; ///< bindless albedo, normalDepth, material, gridSize
        UVec4 params;   ///< x = 1 in hemisphere mode
    };

    static_assert(sizeof(ImpostorInfo) == 80, "ImpostorInfo must match GLSL");

    /// What a pass needs to draw the frame's impostors.
    struct ImpostorDraw
    {
        vk::DescriptorSet set;     ///< see CreateImpostorSetLayout
        vk::Buffer        command; ///< one VkDrawIndirectCommand
    };

    /// Vertex-stage storage: 0 table, 1 survivors, 2 instance transforms.
    /// Pipelines and descriptor sets use identically defined layouts.
    inline vk::DescriptorSetLayout CreateImpostorSetLayout(
        const vk::Device& device)
    {
        std::array<vk::DescriptorSetLayoutBinding, 3> bindings;
        for (std::uint32_t i = 0; i < bindings.size(); ++i)
        {
            bindings[i]
                .setBinding(i)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eVertex);
        }
        return device.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));
    }

} // namespace FREYA_NAMESPACE
