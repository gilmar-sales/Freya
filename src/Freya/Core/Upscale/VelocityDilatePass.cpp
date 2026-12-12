#include "Freya/Core/Upscale/VelocityDilatePass.hpp"

#include "Freya/Internal/VulkanCompat.hpp"

#include <array>
#include <utility>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::uint32_t kTileSize = 8;
    } // namespace

    VelocityDilatePass::VelocityDilatePass(
        const skr::Arc<Device>&        device,
        vk::PipelineLayout             pipelineLayout,
        vk::Pipeline                   pipeline,
        vk::DescriptorSetLayout        setLayout,
        vk::DescriptorPool             descriptorPool,
        std::vector<vk::DescriptorSet> sets,
        std::vector<skr::Arc<Image>>   outputs,
        Extent2D                       extent) :
        mDevice(device), mPipelineLayout(pipelineLayout), mPipeline(pipeline),
        mSetLayout(setLayout), mDescriptorPool(descriptorPool),
        mSets(std::move(sets)), mOutputs(std::move(outputs)), mExtent(extent)
    {
    }

    VelocityDilatePass::~VelocityDilatePass()
    {
        if (!mDevice)
            return;
        const auto device = mDevice->Get();
        device.destroyPipeline(mPipeline);
        device.destroyPipelineLayout(mPipelineLayout);
        device.destroyDescriptorSetLayout(mSetLayout);
        device.destroyDescriptorPool(mDescriptorPool);
    }

    skr::Arc<Image> VelocityDilatePass::GetOutputImage(
        const std::uint32_t frame) const
    {
        if (frame >= mOutputs.size())
            return {};
        return mOutputs[frame];
    }

    void VelocityDilatePass::Execute(vk::CommandBuffer      commandBuffer,
                                     const std::uint32_t    frameIndex,
                                     const skr::Arc<Image>& depth,
                                     const skr::Arc<Image>& velocity,
                                     const skr::Arc<Image>& translucentVelocity,
                                     const skr::Arc<Image>& coverage,
                                     const bool             reverseZ) const
    {
        if (frameIndex >= mOutputs.size() || frameIndex >= mSets.size())
            return;
        const auto& output = mOutputs[frameIndex];
        const auto  range  = vk::ImageSubresourceRange(
            vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
        const auto depthRange = vk::ImageSubresourceRange(
            vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1);

        // Depth and velocity were written as attachments by the G-buffer
        // pass and are read here in compute, so they need a barrier.
        const auto inputBarriers = std::array {
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eDepthStencilAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(depth->GetImage())
                .setSubresourceRange(depthRange),
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(velocity->GetImage())
                .setSubresourceRange(range),
            // Translucent velocity and coverage: written by the resolve.
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(translucentVelocity->GetImage())
                .setSubresourceRange(range),
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(coverage->GetImage())
                .setSubresourceRange(range),
        };
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eColorAttachmentOutput |
                vk::PipelineStageFlagBits::eLateFragmentTests,
            vk::PipelineStageFlagBits::eComputeShader, {}, {}, {},
            inputBarriers);

        const auto toStorage =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eUndefined)
                .setNewLayout(vk::ImageLayout::eGeneral)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setImage(output->GetImage())
                .setSubresourceRange(range);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eComputeShader, {}, {}, {}, toStorage);

        // Rewrite this frame's set: the deferred images belong to the frame.
        const auto depthInfo =
            vk::DescriptorImageInfo()
                .setImageView(depth->GetImageView())
                .setImageLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal);
        const auto velocityInfo =
            vk::DescriptorImageInfo()
                .setImageView(velocity->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        const auto translucentInfo =
            vk::DescriptorImageInfo()
                .setImageView(translucentVelocity->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        const auto coverageInfo =
            vk::DescriptorImageInfo()
                .setImageView(coverage->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        const auto outputInfo =
            vk::DescriptorImageInfo()
                .setImageView(output->GetImageView())
                .setImageLayout(vk::ImageLayout::eGeneral);
        const auto writes = std::array {
            vk::WriteDescriptorSet()
                .setDstSet(mSets[frameIndex])
                .setDstBinding(0)
                .setDescriptorType(vk::DescriptorType::eSampledImage)
                .setImageInfo(depthInfo),
            vk::WriteDescriptorSet()
                .setDstSet(mSets[frameIndex])
                .setDstBinding(1)
                .setDescriptorType(vk::DescriptorType::eSampledImage)
                .setImageInfo(velocityInfo),
            vk::WriteDescriptorSet()
                .setDstSet(mSets[frameIndex])
                .setDstBinding(2)
                .setDescriptorType(vk::DescriptorType::eSampledImage)
                .setImageInfo(translucentInfo),
            vk::WriteDescriptorSet()
                .setDstSet(mSets[frameIndex])
                .setDstBinding(3)
                .setDescriptorType(vk::DescriptorType::eSampledImage)
                .setImageInfo(coverageInfo),
            vk::WriteDescriptorSet()
                .setDstSet(mSets[frameIndex])
                .setDstBinding(4)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setImageInfo(outputInfo),
        };
        mDevice->Get().updateDescriptorSets(writes, {});

        const VelocityDilatePushConstants push {
            .width    = mExtent.width,
            .height   = mExtent.height,
            .reverseZ = reverseZ ? 1u : 0u,
        };
        commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, mPipeline);
        commandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                         mPipelineLayout, 0,
                                         mSets[frameIndex], {});
        commandBuffer.pushConstants(mPipelineLayout,
                                    vk::ShaderStageFlagBits::eCompute, 0,
                                    sizeof(push), &push);
        commandBuffer.dispatch((mExtent.width + kTileSize - 1) / kTileSize,
                               (mExtent.height + kTileSize - 1) / kTileSize,
                               1);

        const auto toSampled =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eGeneral)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(output->GetImage())
                .setSubresourceRange(range);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eComputeShader |
                vk::PipelineStageFlagBits::eFragmentShader,
            {}, {}, {}, toSampled);
    }

} // namespace FREYA_NAMESPACE
