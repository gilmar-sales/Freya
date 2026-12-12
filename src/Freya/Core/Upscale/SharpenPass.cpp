#include "Freya/Core/Upscale/SharpenPass.hpp"

#include "Freya/Internal/VulkanCompat.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace FREYA_NAMESPACE
{
    namespace
    {
        /// Matches the local size of sharpen.comp.
        constexpr std::uint32_t kTileSize = 8;

    } // namespace

    SharpenPass::SharpenPass(const skr::Arc<Device>&        device,
                             vk::PipelineLayout             pipelineLayout,
                             vk::Pipeline                   pipeline,
                             vk::DescriptorSetLayout        setLayout,
                             vk::DescriptorPool             descriptorPool,
                             std::vector<vk::DescriptorSet> sets,
                             std::vector<skr::Arc<Image>>   inputs,
                             std::vector<skr::Arc<Image>>   outputs,
                             Extent2D                       extent) :
        mDevice(device), mPipelineLayout(pipelineLayout), mPipeline(pipeline),
        mSetLayout(setLayout), mDescriptorPool(descriptorPool),
        mSets(std::move(sets)), mInputs(std::move(inputs)),
        mOutputs(std::move(outputs)), mExtent(extent)
    {
    }

    SharpenPass::~SharpenPass()
    {
        if (!mDevice)
            return;
        const auto device = mDevice->Get();
        device.destroyPipeline(mPipeline);
        device.destroyPipelineLayout(mPipelineLayout);
        device.destroyDescriptorSetLayout(mSetLayout);
        device.destroyDescriptorPool(mDescriptorPool);
    }

    skr::Arc<Image> SharpenPass::GetOutputImage(const std::uint32_t frame) const
    {
        if (frame >= mOutputs.size())
            return {};
        return mOutputs[frame];
    }

    void SharpenPass::Execute(vk::CommandBuffer commandBuffer,
                              const std::uint32_t frameIndex,
                              const float         sharpness) const
    {
        if (frameIndex >= mOutputs.size() || frameIndex >= mInputs.size())
            return;

        const auto& input  = mInputs[frameIndex];
        const auto& output = mOutputs[frameIndex];
        const auto  range  = vk::ImageSubresourceRange(
            vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);

        // The input is the upscaler output, shader-read after its compute
        // writes. The output is undefined before this pass; its previous
        // contents were read by the composite of an earlier frame.
        const auto inputBarrier =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(input->GetImage())
                .setSubresourceRange(range);
        const auto toStorage =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eUndefined)
                .setNewLayout(vk::ImageLayout::eGeneral)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setImage(output->GetImage())
                .setSubresourceRange(range);
        const auto barriers = std::array { inputBarrier, toStorage };
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader |
                vk::PipelineStageFlagBits::eFragmentShader,
            vk::PipelineStageFlagBits::eComputeShader, {}, {}, {}, barriers);

        const SharpenPushConstants push {
            .sharpness = std::clamp(sharpness, 0.0f, 1.0f),
            .width     = mExtent.width,
            .height    = mExtent.height,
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
