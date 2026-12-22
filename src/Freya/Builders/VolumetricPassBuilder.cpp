#include "Freya/Builders/VolumetricPassBuilder.hpp"

#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
    VolumetricPassBuilder::VolumetricPassBuilder(
        const skr::Arc<Device>&               device,
        const skr::Arc<WindowOptions>&        freyaOptions,
        const skr::Arc<EngineOptions>&        engineOptions,
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mDevice(device), mWindowOptions(freyaOptions),
        mEngineOptions(engineOptions), mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<VolumetricPass> VolumetricPassBuilder::Build(
        const vk::DescriptorSetLayout lightingSetLayout)
    {
        const auto frameCount = mWindowOptions->frameCount;
        auto&      vkDevice   = mDevice->Get();

        const auto& root = mEngineOptions->shaderRoot;
        auto        shader =
            mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/Volumetric/vol_scatter.comp.spv")
                .Build();

        // Set 1: this frame's output volume (write-only storage image).
        auto volumeBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        auto volumeSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(volumeBindings));

        auto poolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(frameCount),
        };
        auto descriptorPool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                frameCount));

        auto volumeLayouts =
            std::vector<vk::DescriptorSetLayout>(frameCount, volumeSetLayout);
        auto volumeSets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(descriptorPool)
                .setSetLayouts(volumeLayouts));

        // 64 bytes: VolumePush in vol_scatter.comp.
        auto push = vk::PushConstantRange()
                        .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                        .setOffset(0)
                        .setSize(64);

        const auto setLayouts =
            std::array { lightingSetLayout, volumeSetLayout };
        auto pipelineLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(setLayouts)
                .setPushConstantRanges(push));

        auto stage = vk::PipelineShaderStageCreateInfo()
                         .setStage(vk::ShaderStageFlagBits::eCompute)
                         .setModule(shader->Get())
                         .setPName("main");
        auto pipeline =
            vkDevice
                .createComputePipeline(
                    mDevice->GetPipelineCache(),
                    vk::ComputePipelineCreateInfo().setStage(stage).setLayout(
                        pipelineLayout))
                .value;

        vkDevice.destroyShaderModule(shader->Get());

        // Linear filtering across slices; clamp-to-edge keeps the near and
        // far ends of the volume defined.
        auto sampler = vkDevice.createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

        VolumetricResources resources;
        resources.pipeline        = pipeline;
        resources.pipelineLayout  = pipelineLayout;
        resources.volumeSetLayout = volumeSetLayout;
        resources.descriptorPool  = descriptorPool;
        resources.volumeSets      = std::move(volumeSets);
        resources.sampler         = sampler;

        return skr::MakeArc<VolumetricPass>(mDevice,
                                            std::move(resources),
                                            frameCount);
    }
} // namespace FREYA_NAMESPACE
