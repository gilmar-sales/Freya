#include "Freya/Builders/AutoExposurePassBuilder.hpp"

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
    AutoExposurePassBuilder::AutoExposurePassBuilder(
        const skr::Arc<Device>&               device,
        const skr::Arc<WindowOptions>&        freyaOptions,
        const skr::Arc<EngineOptions>&        engineOptions,
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mDevice(device), mWindowOptions(freyaOptions),
        mEngineOptions(engineOptions), mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<AutoExposurePass> AutoExposurePassBuilder::Build()
    {
        const auto frameCount = mWindowOptions->frameCount;
        auto&      vkDevice   = mDevice->Get();

        const auto& root       = mEngineOptions->shaderRoot;
        auto        loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };
        auto histogramShader = loadShader("Post/exposure_histogram.comp.spv");
        auto resolveShader   = loadShader("Post/exposure_resolve.comp.spv");

        // Set 0: histogram (scene sampler, histogram buffer).
        auto histogramBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        auto histogramSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(histogramBindings));

        // Set 0: resolve (histogram, state, result).
        auto resolveBindings = std::array {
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
        };
        auto resolveSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(resolveBindings));

        auto poolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(4 * frameCount),
        };
        auto descriptorPool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                2 * frameCount));

        auto histogramLayouts = std::vector<vk::DescriptorSetLayout>(
            frameCount, histogramSetLayout);
        auto histogramSets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(descriptorPool)
                .setSetLayouts(histogramLayouts));

        auto resolveLayouts =
            std::vector<vk::DescriptorSetLayout>(frameCount, resolveSetLayout);
        auto resolveSets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(descriptorPool)
                .setSetLayouts(resolveLayouts));

        // Buffers. The histogram starts empty, the state at 0 EV (factor 1)
        // and every result at 1.0, so a first frame is neutral.
        std::array<std::uint32_t, kAutoExposureBins> emptyHistogram {};
        auto                                         histogram =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(sizeof(emptyHistogram))
                .SetData(emptyHistogram.data())
                .Build();

        float zeroEv = 0.0f;
        auto  state  = BufferBuilder(mDevice)
                           .SetUsage(BufferUsage::Storage)
                           .SetSize(sizeof(float))
                           .SetData(&zeroEv)
                           .Build();

        std::vector<skr::Arc<Buffer>> results;
        results.reserve(frameCount);
        for (std::uint32_t frame = 0; frame < frameCount; ++frame)
        {
            std::array unity { 1.0f, 1.0f }; // factor, exposure
            results.push_back(BufferBuilder(mDevice)
                                  .SetUsage(BufferUsage::Storage)
                                  .SetSize(sizeof(unity))
                                  .SetData(unity.data())
                                  .Build());
        }

        // Write the per-frame resolve sets once; the scene is bound later.
        for (std::uint32_t frame = 0; frame < frameCount; ++frame)
        {
            auto histogramInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(histogram->Get())
                    .setOffset(0)
                    .setRange(VK_WHOLE_SIZE);
            auto stateInfo = vk::DescriptorBufferInfo()
                                 .setBuffer(state->Get())
                                 .setOffset(0)
                                 .setRange(VK_WHOLE_SIZE);
            auto resultInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(results[frame]->Get())
                    .setOffset(0)
                    .setRange(VK_WHOLE_SIZE);

            auto histogramWrite =
                vk::WriteDescriptorSet()
                    .setDstSet(histogramSets[frame])
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(histogramInfo);

            auto writes = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(resolveSets[frame])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(histogramInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(resolveSets[frame])
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(stateInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(resolveSets[frame])
                    .setDstBinding(2)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(resultInfo),
            };
            vkDevice.updateDescriptorSets(histogramWrite, nullptr);
            vkDevice.updateDescriptorSets(
                static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                nullptr);
        }

        // Pipelines.
        auto pushHistogram =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(24);
        auto histogramLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(histogramSetLayout)
                .setPushConstantRanges(pushHistogram));

        auto pushResolve =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(52);
        auto resolveLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(resolveSetLayout)
                .setPushConstantRanges(pushResolve));

        auto histogramStage =
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eCompute)
                .setModule(histogramShader->Get())
                .setPName("main");
        auto histogramPipeline =
            vkDevice
                .createComputePipeline(mDevice->GetPipelineCache(),
                                       vk::ComputePipelineCreateInfo()
                                           .setStage(histogramStage)
                                           .setLayout(histogramLayout))
                .value;

        auto resolveStage =
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eCompute)
                .setModule(resolveShader->Get())
                .setPName("main");
        auto resolvePipeline =
            vkDevice
                .createComputePipeline(mDevice->GetPipelineCache(),
                                       vk::ComputePipelineCreateInfo()
                                           .setStage(resolveStage)
                                           .setLayout(resolveLayout))
                .value;

        vkDevice.destroyShaderModule(histogramShader->Get());
        vkDevice.destroyShaderModule(resolveShader->Get());

        AutoExposureResources resources;
        resources.histogramPipeline  = histogramPipeline;
        resources.resolvePipeline    = resolvePipeline;
        resources.histogramLayout    = histogramLayout;
        resources.resolveLayout      = resolveLayout;
        resources.histogramSetLayout = histogramSetLayout;
        resources.resolveSetLayout   = resolveSetLayout;
        resources.descriptorPool     = descriptorPool;
        resources.histogramSets      = std::move(histogramSets);
        resources.resolveSets        = std::move(resolveSets);
        resources.histogram          = histogram;
        resources.state              = state;
        resources.results            = std::move(results);

        return skr::MakeArc<AutoExposurePass>(
            mDevice, std::move(resources), frameCount);
    }
} // namespace FREYA_NAMESPACE
