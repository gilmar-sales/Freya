#include "Freya/Builders/SharpenPassBuilder.hpp"

#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include <array>
#include <utility>

namespace FREYA_NAMESPACE
{
    SharpenPassBuilder::SharpenPassBuilder(const skr::Arc<Device>& device,
                                           const std::string&      shaderRoot,
                                           skr::ServiceProvider& serviceProvider) :
        mDevice(device),
        mShaderRoot(shaderRoot), mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<SharpenPass> SharpenPassBuilder::Build(
        const std::vector<skr::Arc<Image>>& inputs,
        const Extent2D                      extent,
        const std::uint32_t                 frameCount)
    {
        const auto shader =
            mServiceProvider.GetService<ShaderModuleBuilder>()
                ->SetFilePath(mShaderRoot + "/Post/sharpen.comp.spv")
                .Build();

        auto imageBuilder = mServiceProvider.GetService<ImageBuilder>();
        std::vector<skr::Arc<Image>> outputs;
        outputs.reserve(frameCount);
        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            outputs.push_back(imageBuilder->SetUsage(ImageUsage::UpscaleOutput)
                                  .SetWidth(extent.width)
                                  .SetHeight(extent.height)
                                  .Build());
        }

        const auto device = mDevice->Get();

        const auto bindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eSampledImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        const auto setLayout = device.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        const auto pushRange = vk::PushConstantRange()
                                   .setStageFlags(
                                       vk::ShaderStageFlagBits::eCompute)
                                   .setOffset(0)
                                   .setSize(sizeof(SharpenPushConstants));
        const auto pipelineLayout = device.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(setLayout)
                .setPushConstantRanges(pushRange));

        const auto stage = vk::PipelineShaderStageCreateInfo()
                               .setStage(vk::ShaderStageFlagBits::eCompute)
                               .setModule(shader->Get())
                               .setPName("main");
        const auto pipeline =
            device
                .createComputePipeline(mDevice->GetPipelineCache(),
                                       vk::ComputePipelineCreateInfo()
                                           .setStage(stage)
                                           .setLayout(pipelineLayout))
                .value;

        const auto poolSizes = std::array {
            vk::DescriptorPoolSize(vk::DescriptorType::eSampledImage,
                                   frameCount),
            vk::DescriptorPoolSize(vk::DescriptorType::eStorageImage,
                                   frameCount),
        };
        const auto pool = device.createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setMaxSets(frameCount)
                .setPoolSizes(poolSizes));

        const std::vector<vk::DescriptorSetLayout> layouts(frameCount,
                                                           setLayout);
        auto sets = device.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(pool)
                .setSetLayouts(layouts));

        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            const auto sampledInfo =
                vk::DescriptorImageInfo()
                    .setImageView(inputs[i]->GetImageView())
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
            const auto storageInfo =
                vk::DescriptorImageInfo()
                    .setImageView(outputs[i]->GetImageView())
                    .setImageLayout(vk::ImageLayout::eGeneral);
            const auto writes = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(sets[i])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eSampledImage)
                    .setImageInfo(sampledInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(sets[i])
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setImageInfo(storageInfo),
            };
            device.updateDescriptorSets(writes, {});
        }

        return skr::MakeArc<SharpenPass>(mDevice, pipelineLayout, pipeline,
                                         setLayout, pool, std::move(sets),
                                         inputs, std::move(outputs), extent);
    }

} // namespace FREYA_NAMESPACE
