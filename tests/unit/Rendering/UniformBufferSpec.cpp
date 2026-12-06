#include "Freya/Core/Vulkan/UniformBuffer.hpp"

#include <gtest/gtest.h>

TEST(UniformBuffer, Stay256ByteAlignedForUboRings)
{
    static_assert(sizeof(fra::ProjectionUniformBuffer) % 256 == 0);
    static_assert(sizeof(fra::LightUniformBuffer) % 256 == 0);
    static_assert(sizeof(fra::ShadowUniformBuffer) % 256 == 0);
    static_assert(fra::MAX_LIGHTS == fra::kMaxLights);
    static_assert(fra::MAX_SHADOW_CASCADES == 4u);
}

TEST(UniformBuffer, LightLayoutsMatchGlsl)
{
    // LightBuffer header (std140) and GpuLight (std430), see
    // Shaders/Include/light_data.inc.
    static_assert(offsetof(fra::LightUniformBuffer, cameraForward) == 16);
    static_assert(offsetof(fra::LightUniformBuffer, lightCount) == 32);
    static_assert(offsetof(fra::LightUniformBuffer, globalLightCount) == 36);
    static_assert(offsetof(fra::LightUniformBuffer, iblIntensity) == 40);
    static_assert(offsetof(fra::LightUniformBuffer, exposure) == 44);
    static_assert(sizeof(fra::GpuLight) == 96);
    static_assert(offsetof(fra::GpuLight, tangentRange) == 64);
    static_assert(offsetof(fra::GpuLight, idPad) == 80);
    // Light indices are stored as 16-bit halves in the tile lists.
    static_assert(fra::kMaxLights <= 65536u);
    static_assert(fra::kLightTileStride == 1u + fra::kMaxLightsPerTile / 2u);
}

TEST(UniformBuffer, ShadowMemberOffsetsMatchGlslStd140)
{
    static_assert(offsetof(fra::ShadowUniformBuffer, cascadeViewProj) == 0);
    static_assert(offsetof(fra::ShadowUniformBuffer, cascadeSplits) == 256);
    static_assert(offsetof(fra::ShadowUniformBuffer, params) == 272);
    static_assert(offsetof(fra::ShadowUniformBuffer, spotViewProj) == 288);
    static_assert(offsetof(fra::ShadowUniformBuffer, spotLightIndex) == 544);
    static_assert(offsetof(fra::ShadowUniformBuffer, pointLightPosFar) == 560);
    static_assert(offsetof(fra::ShadowUniformBuffer, pointFaceViewProj) == 656);
}
