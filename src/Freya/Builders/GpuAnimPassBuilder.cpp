#include "Freya/Builders/GpuAnimPassBuilder.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Internal/GpuAnimPassImpl.hpp"

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Gpu/GpuAnimCacheLayout.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    skr::Arc<GpuAnimPass> GpuAnimPassBuilder::Build()
    {
        const bool quantize =
            HasFlag(mWindowOptions->animFlags, AnimFlags::QuantizeJoints);

        // Validate the cache layout before any GPU allocation.
        const auto jointStride =
            quantize ? sizeof(GpuQuantJoint) : sizeof(GpuFloatJoint);
        const auto maxStorageRange = static_cast<std::uint64_t>(
            mDevice->GetPhysicalDevice()
                ->Get()
                .getProperties()
                .limits.maxStorageBufferRange);
        auto layoutOrError = ResolveGpuAnimCacheLayout(
            mWindowOptions->gpuAnimClipCapacity,
            mWindowOptions->gpuAnimBakeBytes,
            static_cast<std::uint32_t>(jointStride),
            static_cast<std::uint32_t>(sizeof(GpuClipHeader)), maxStorageRange);
        if (!layoutOrError)
            throw std::invalid_argument(
                "GpuAnimPass: " + layoutOrError.error());
        const GpuAnimCacheLayout layout = *layoutOrError;
        // The inverse bind matrices are the largest per-skeleton slab.
        auto skeletonsOrError = ResolveGpuAnimSkeletonCapacity(
            mWindowOptions->gpuAnimSkeletonCapacity,
            GpuAnimPass::kMaxJoints * sizeof(Mat4), maxStorageRange);
        if (!skeletonsOrError)
            throw std::invalid_argument(
                "GpuAnimPass: " + skeletonsOrError.error());
        const std::uint32_t skeletonCapacity = *skeletonsOrError;
        const std::uint32_t atlasJoints =
            GpuAnimPass::kMaxJoints * skeletonCapacity;

        mLogger->LogTrace(
            "GPU anim cache: {} clip headers, {} samples ({} bytes)",
            layout.clipCapacity, layout.sampleCapacity, layout.sampleBytes);

        const auto shaderPath = mEngineOptions->shaderRoot +
                                (quantize ? "/Anim/skin_bake_quant.comp.spv"
                                          : "/Anim/skin_bake.comp.spv");
        auto       shader = mServiceProvider->GetService<ShaderModuleBuilder>()
                                ->SetFilePath(shaderPath)
                                .Build();

        const auto parentsBytes =
            static_cast<std::uint32_t>(atlasJoints * sizeof(std::int32_t));
        const auto invBindBytes =
            static_cast<std::uint32_t>(atlasJoints * sizeof(Mat4));
        const auto skelHdrBytes = static_cast<std::uint32_t>(
            skeletonCapacity * sizeof(GpuSkeletonHeader));
        const auto clipHdrBytes =
            static_cast<std::uint32_t>(layout.headerBytes);
        const auto jointsBytes = static_cast<std::uint32_t>(layout.sampleBytes);
        const auto instBytes   = static_cast<std::uint32_t>(
            GpuAnimPass::kMaxInstances * sizeof(GpuAnimInstance));
        const auto maskBytes =
            static_cast<std::uint32_t>(atlasJoints * sizeof(float));
        const auto restBytes =
            static_cast<std::uint32_t>(atlasJoints * jointStride);
        const auto scratchCount =
            GpuAnimPass::kMaxInstances * GpuAnimPass::kMaxJoints;
        const auto localScratchBytes =
            static_cast<std::uint32_t>(scratchCount * sizeof(GpuScratchJoint));
        const auto globalScratchBytes =
            static_cast<std::uint32_t>(scratchCount * sizeof(Mat4));
        const auto readbackBytes =
            static_cast<std::uint32_t>(GpuAnimPass::kMaxJoints * sizeof(Mat4));
        const auto frameCount =
            std::max(1u, mBoneResources ? mBoneResources->GetFrameCount()
                                        : mWindowOptions->frameCount);
        const FrameUploadLayout instanceLayout(
            frameCount, instBytes,
            mDevice->GetPhysicalDevice()
                ->Get()
                .getProperties()
                .limits.minStorageBufferOffsetAlignment);
        const auto extractRingBytes = static_cast<std::uint32_t>(
            frameCount * GpuAnimPass::kMaxExtractJoints * sizeof(Mat4));

        const GpuAnimCacheConfig cacheConfig {
            .quantized        = quantize,
            .clipCapacity     = layout.clipCapacity,
            .sampleCapacity   = layout.sampleCapacity,
            .skeletonCapacity = skeletonCapacity,
        };
        // Windows with the same settings share clips and skeletons.
        const auto cache = mCacheRegistry->Acquire(cacheConfig, [&] {
            mLogger->LogTrace("Creating GPU anim cache");
            auto created = skr::MakeArc<GpuAnimCache>(cacheConfig, layout);
            auto storage = [&](const std::uint32_t size) {
                return BufferBuilder(mDevice)
                    .SetUsage(BufferUsage::Storage)
                    .SetSize(size)
                    .Build();
            };
            // Compute-only intermediates: never mapped, keep them in VRAM.
            auto deviceLocal = [&](const std::uint32_t size) {
                return BufferBuilder(mDevice)
                    .SetUsage(BufferUsage::Storage)
                    .SetSize(size)
                    .SetDeviceLocal()
                    .Build();
            };
            created->parentsBuffer = storage(parentsBytes);
            created->invBindBuffer = storage(invBindBytes);
            created->skeletonHeaderBuffer =
                storage(std::max(skelHdrBytes, 256u));
            created->clipHeaderBuffer   = storage(std::max(clipHdrBytes, 256u));
            created->jointsBuffer       = storage(jointsBytes);
            created->boneMaskBuffer     = storage(std::max(maskBytes, 256u));
            created->restJointsBuffer   = storage(restBytes);
            created->localScratchBuffer = deviceLocal(localScratchBytes);
            created->globalScratchBuffer = deviceLocal(globalScratchBytes);
            return created;
        });

        auto instanceBuf =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(instanceLayout.Size())
                .Build();
        auto readbackBuf =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Readback)
                .SetSize(readbackBytes)
                .Build();
        auto extractRingBuf =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Readback)
                .SetSize(std::max(extractRingBytes, 256u))
                .Build();

        const auto animBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(2)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(3)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(4)
                .setDescriptorType(vk::DescriptorType::eStorageBufferDynamic)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(5)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(6)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(7)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(8)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(9)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        auto animSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(animBindings));

        const auto poolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(9),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBufferDynamic)
                .setDescriptorCount(1),
        };
        auto animPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setMaxSets(1).setPoolSizes(
                poolSizes));

        auto animSet = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(animPool)
                .setSetLayouts(animSetLayout))[0];

        auto writeSsbo = [&](const std::uint32_t     binding,
                             const skr::Arc<Buffer>& buf,
                             const vk::DeviceSize    size) {
            auto info = vk::DescriptorBufferInfo()
                            .setBuffer(buf->Get())
                            .setOffset(0)
                            .setRange(size);
            auto write =
                vk::WriteDescriptorSet()
                    .setDstSet(animSet)
                    .setDstBinding(binding)
                    .setDescriptorType(
                        binding == 4 ? vk::DescriptorType::eStorageBufferDynamic
                                     : vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(info);
            mDevice->Get().updateDescriptorSets(write, {});
        };

        writeSsbo(0, cache->parentsBuffer, parentsBytes);
        writeSsbo(1, cache->invBindBuffer, invBindBytes);
        writeSsbo(2, cache->clipHeaderBuffer, std::max(clipHdrBytes, 256u));
        writeSsbo(3, cache->jointsBuffer, jointsBytes);
        writeSsbo(4, instanceBuf, instBytes);
        writeSsbo(5, cache->boneMaskBuffer, std::max(maskBytes, 256u));
        writeSsbo(6, cache->restJointsBuffer, restBytes);
        writeSsbo(7, cache->localScratchBuffer, localScratchBytes);
        writeSsbo(8, cache->globalScratchBuffer, globalScratchBytes);
        writeSsbo(9, cache->skeletonHeaderBuffer, std::max(skelHdrBytes, 256u));

        const auto pushRange =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(sizeof(std::uint32_t) * 4u);

        const auto setLayouts =
            std::array { mBoneResources->GetLayout(), animSetLayout };
        auto pipelineLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(setLayouts)
                .setPushConstantRanges(pushRange));

        auto stage = vk::PipelineShaderStageCreateInfo()
                         .setStage(vk::ShaderStageFlagBits::eCompute)
                         .setModule(shader->Get())
                         .setPName("main");

        mLogger->LogTrace("Creating compute pipeline ({})",
                          (quantize ? "skin_bake_quant" : "skin_bake"));
        auto pipeline =
            mDevice->Get()
                .createComputePipeline(
                    mDevice->GetPipelineCache(),
                    vk::ComputePipelineCreateInfo().setStage(stage).setLayout(
                        pipelineLayout))
                .value;

        mLogger->LogTrace("Created compute pipeline");

        mDevice->Get().destroyShaderModule(shader->Get());

        return skr::MakeArc<GpuAnimPass>(std::make_unique<GpuAnimPass::Impl>(
            mDevice, mBoneResources, pipelineLayout, pipeline, animSetLayout,
            animPool, animSet, cache, instanceBuf, readbackBuf, extractRingBuf,
            frameCount));
    }

} // namespace FREYA_NAMESPACE
