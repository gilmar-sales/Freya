#include "Freya/Builders/CloudPassBuilder.hpp"

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::uint32_t kShapeSize   = 128; ///< voxels per side
        constexpr std::uint32_t kDetailSize  = 32;
        constexpr vk::Format    kNoiseFormat = vk::Format::eR8G8B8A8Unorm;

        /// Weather map (cloud_weather.comp): 1024^2 texels over 64 km.
        constexpr std::uint32_t kWeatherSize  = 1024;
        constexpr std::uint32_t kWeatherBins  = 1024;
        constexpr std::uint32_t kWeatherCells = 256; ///< 16 x 16 parents
        constexpr vk::Format    kWeatherRaw   = vk::Format::eR32G32B32A32Sfloat;
        constexpr vk::Format    kWeatherFormat = vk::Format::eR8G8B8A8Unorm;

        /// Push constants of cloud_noise.comp (NoisePush). 8 bytes.
        struct NoisePush
        {
            std::uint32_t size;
            std::uint32_t kind;
        };

        /// A 3D rgba8 volume, sampled by the march and written by the bake.
        skr::Arc<Image> createNoiseVolume(const skr::Arc<Device>& device,
                                          const std::uint32_t     size)
        {
            auto& vkDevice  = device->Get();
            auto& allocator = device->GetAllocator();

            VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            info.imageType   = VK_IMAGE_TYPE_3D;
            info.format      = static_cast<VkFormat>(kNoiseFormat);
            info.extent      = { size, size, size };
            info.mipLevels   = 1;
            info.arrayLayers = 1;
            info.samples     = VK_SAMPLE_COUNT_1_BIT;
            info.tiling      = VK_IMAGE_TILING_OPTIMAL;
            info.usage =
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

            const auto created = allocator->CreateImage(info, 1.0f);
            const auto image   = vk::Image(static_cast<VkImage>(created.image));

            const auto viewInfo =
                vk::ImageViewCreateInfo()
                    .setImage(image)
                    .setViewType(vk::ImageViewType::e3D)
                    .setFormat(kNoiseFormat)
                    .setSubresourceRange(
                        vk::ImageSubresourceRange()
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setBaseMipLevel(0)
                            .setLevelCount(1)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1));
            const auto view = vkDevice.createImageView(viewInfo);

            return skr::MakeArc<Image>(
                device, image, view, created.allocation, kNoiseFormat, 1);
        }

        /// A 2D storage image of `size` x `size` texels, sampled later.
        skr::Arc<Image> createStorageImage(const skr::Arc<Device>& device,
                                           const vk::Format        format,
                                           const std::uint32_t     size)
        {
            auto& vkDevice  = device->Get();
            auto& allocator = device->GetAllocator();

            VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            info.imageType   = VK_IMAGE_TYPE_2D;
            info.format      = static_cast<VkFormat>(format);
            info.extent      = { size, size, 1 };
            info.mipLevels   = 1;
            info.arrayLayers = 1;
            info.samples     = VK_SAMPLE_COUNT_1_BIT;
            info.tiling      = VK_IMAGE_TILING_OPTIMAL;
            info.usage =
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

            const auto created = allocator->CreateImage(info, 1.0f);
            const auto image   = vk::Image(static_cast<VkImage>(created.image));

            const auto viewInfo =
                vk::ImageViewCreateInfo()
                    .setImage(image)
                    .setViewType(vk::ImageViewType::e2D)
                    .setFormat(format)
                    .setSubresourceRange(
                        vk::ImageSubresourceRange()
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setBaseMipLevel(0)
                            .setLevelCount(1)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1));
            const auto view = vkDevice.createImageView(viewInfo);

            return skr::MakeArc<Image>(
                device, image, view, created.allocation, format, 1);
        }
    } // namespace

    CloudPassBuilder::CloudPassBuilder(
        const skr::Arc<Device>&               device,
        const skr::Arc<WindowOptions>&        freyaOptions,
        const skr::Arc<EngineOptions>&        engineOptions,
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mDevice(device), mWindowOptions(freyaOptions),
        mEngineOptions(engineOptions), mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<CloudPass> CloudPassBuilder::Build(
        const skr::Arc<CommandPool>& commandPool)
    {
        const auto frameCount = mWindowOptions->frameCount;
        auto&      vkDevice   = mDevice->Get();

        const auto& root       = mEngineOptions->shaderRoot;
        auto        loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };

        CloudResources resources;
        resources.shape  = createNoiseVolume(mDevice, kShapeSize);
        resources.detail = createNoiseVolume(mDevice, kDetailSize);

        // One-time bake: cloud_noise.comp writes both volumes, then they stay
        // in SHADER_READ_ONLY_OPTIMAL for the march.
        {
            auto bakeShader = loadShader("Volumetric/cloud_noise.comp.spv");

            auto bakeBinding = std::array {
                vk::DescriptorSetLayoutBinding()
                    .setBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setDescriptorCount(1)
                    .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            };
            auto bakeSetLayout = vkDevice.createDescriptorSetLayout(
                vk::DescriptorSetLayoutCreateInfo().setBindings(bakeBinding));

            auto bakePoolSize = std::array {
                vk::DescriptorPoolSize()
                    .setType(vk::DescriptorType::eStorageImage)
                    .setDescriptorCount(1),
            };
            auto bakePool = vkDevice.createDescriptorPool(
                vk::DescriptorPoolCreateInfo()
                    .setPoolSizes(bakePoolSize)
                    .setMaxSets(1));
            const auto bakeSetLayouts = std::array { bakeSetLayout };
            auto       bakeSet        = vkDevice.allocateDescriptorSets(
                vk::DescriptorSetAllocateInfo()
                    .setDescriptorPool(bakePool)
                    .setSetLayouts(bakeSetLayouts))[0];

            auto bakePush =
                vk::PushConstantRange()
                    .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                    .setOffset(0)
                    .setSize(sizeof(NoisePush));
            auto bakeLayout = vkDevice.createPipelineLayout(
                vk::PipelineLayoutCreateInfo()
                    .setSetLayouts(bakeSetLayouts)
                    .setPushConstantRanges(bakePush));

            auto bakeStage = vk::PipelineShaderStageCreateInfo()
                                 .setStage(vk::ShaderStageFlagBits::eCompute)
                                 .setModule(bakeShader->Get())
                                 .setPName("main");
            auto bakePipeline =
                vkDevice
                    .createComputePipeline(mDevice->GetPipelineCache(),
                                           vk::ComputePipelineCreateInfo()
                                               .setStage(bakeStage)
                                               .setLayout(bakeLayout))
                    .value;
            vkDevice.destroyShaderModule(bakeShader->Get());

            const auto subresource =
                vk::ImageSubresourceRange()
                    .setAspectMask(vk::ImageAspectFlagBits::eColor)
                    .setBaseMipLevel(0)
                    .setLevelCount(1)
                    .setBaseArrayLayer(0)
                    .setLayerCount(1);

            const std::array<std::pair<const skr::Arc<Image>*, NoisePush>, 2>
                volumes { {
                    { &resources.shape, NoisePush { kShapeSize, 0u } },
                    { &resources.detail, NoisePush { kDetailSize, 1u } },
                } };

            for (const auto& [volume, push] : volumes)
            {
                const auto image = (*volume)->GetImage();
                const auto imageInfo =
                    vk::DescriptorImageInfo()
                        .setImageView((*volume)->GetImageView())
                        .setImageLayout(vk::ImageLayout::eGeneral);
                vkDevice.updateDescriptorSets(
                    vk::WriteDescriptorSet()
                        .setDstSet(bakeSet)
                        .setDstBinding(0)
                        .setDescriptorType(vk::DescriptorType::eStorageImage)
                        .setDescriptorCount(1)
                        .setImageInfo(imageInfo),
                    nullptr);

                auto commandBuffer = commandPool->CreateCommandBuffer();
                commandBuffer.begin(vk::CommandBufferBeginInfo().setFlags(
                    vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

                auto toGeneral =
                    vk::ImageMemoryBarrier()
                        .setOldLayout(vk::ImageLayout::eUndefined)
                        .setNewLayout(vk::ImageLayout::eGeneral)
                        .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                        .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                        .setImage(image)
                        .setSubresourceRange(subresource)
                        .setSrcAccessMask({})
                        .setDstAccessMask(vk::AccessFlagBits::eShaderWrite);
                commandBuffer.pipelineBarrier(
                    vk::PipelineStageFlagBits::eTopOfPipe,
                    vk::PipelineStageFlagBits::eComputeShader, {}, 0, nullptr,
                    0, nullptr, 1, &toGeneral);

                commandBuffer.bindPipeline(
                    vk::PipelineBindPoint::eCompute, bakePipeline);
                commandBuffer.bindDescriptorSets(
                    vk::PipelineBindPoint::eCompute, bakeLayout, 0, 1, &bakeSet,
                    0, nullptr);
                commandBuffer.pushConstants(
                    bakeLayout, vk::ShaderStageFlagBits::eCompute, 0,
                    sizeof(push), &push);
                // The shader's workgroup is 4 x 4 x 4 voxels.
                commandBuffer.dispatch(
                    push.size / 4u, push.size / 4u, push.size / 4u);

                auto toRead =
                    vk::ImageMemoryBarrier()
                        .setOldLayout(vk::ImageLayout::eGeneral)
                        .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                        .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                        .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                        .setImage(image)
                        .setSubresourceRange(subresource)
                        .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                        .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
                commandBuffer.pipelineBarrier(
                    vk::PipelineStageFlagBits::eComputeShader,
                    vk::PipelineStageFlagBits::eComputeShader |
                        vk::PipelineStageFlagBits::eFragmentShader,
                    {}, 0, nullptr, 0, nullptr, 1, &toRead);

                commandBuffer.end();

                const auto submitInfo = vk::SubmitInfo()
                                            .setCommandBufferCount(1)
                                            .setPCommandBuffers(&commandBuffer);
                mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(), submitInfo);
                commandPool->FreeCommandBuffer(commandBuffer);
            }

            vkDevice.destroyPipeline(bakePipeline);
            vkDevice.destroyPipelineLayout(bakeLayout);
            vkDevice.destroyDescriptorPool(bakePool);
            vkDevice.destroyDescriptorSetLayout(bakeSetLayout);
        }

        // Set 0 (per frame): uniforms, depth, shape and detail.
        auto sceneBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(2)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(3)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(4)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        resources.sceneSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(sceneBindings));

        // Set 1 (per frame): this frame's output.
        auto outputBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        resources.outputSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(outputBindings));

        auto poolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(4 * frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(frameCount + 2),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(2),
        };
        // Sets: per frame scene and output, plus one weather set.
        resources.descriptorPool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                2 * frameCount + 1));

        const auto sceneLayouts = std::vector<vk::DescriptorSetLayout>(
            frameCount, resources.sceneSetLayout);
        const auto outputLayouts = std::vector<vk::DescriptorSetLayout>(
            frameCount, resources.outputSetLayout);
        resources.sceneSets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(resources.descriptorPool)
                .setSetLayouts(sceneLayouts));
        resources.outputSets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(resources.descriptorPool)
                .setSetLayouts(outputLayouts));

        const auto setLayouts =
            std::array { resources.sceneSetLayout, resources.outputSetLayout };
        resources.pipelineLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(setLayouts));

        auto marchShader = loadShader("Volumetric/cloud_march.comp.spv");
        auto marchStage =
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eCompute)
                .setModule(marchShader->Get())
                .setPName("main");
        resources.pipeline =
            vkDevice
                .createComputePipeline(mDevice->GetPipelineCache(),
                                       vk::ComputePipelineCreateInfo()
                                           .setStage(marchStage)
                                           .setLayout(resources.pipelineLayout))
                .value;
        vkDevice.destroyShaderModule(marchShader->Get());

        // Weather map. Storage only: CloudPass rebuilds it in place, when the
        // distribution or the seed changes (cloud_weather.comp, four passes).
        resources.weatherRaw =
            createStorageImage(mDevice, kWeatherRaw, kWeatherSize);
        resources.weatherMap =
            createStorageImage(mDevice, kWeatherFormat, kWeatherSize);
        resources.weatherBins =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(kWeatherBins * sizeof(std::uint32_t))
                .Build();
        resources.weatherCells =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(kWeatherCells * 4u * sizeof(float))
                .Build();

        // Set (weather): raw and map images, histogram bins, cells.
        auto weatherBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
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
        };
        resources.weatherSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(weatherBindings));
        const auto weatherLayouts = std::array { resources.weatherSetLayout };
        resources.weatherSet      = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(resources.descriptorPool)
                .setSetLayouts(weatherLayouts))[0];

        {
            const auto rawInfo =
                vk::DescriptorImageInfo()
                    .setImageLayout(vk::ImageLayout::eGeneral)
                    .setImageView(resources.weatherRaw->GetImageView());
            const auto mapInfo =
                vk::DescriptorImageInfo()
                    .setImageLayout(vk::ImageLayout::eGeneral)
                    .setImageView(resources.weatherMap->GetImageView());
            const auto binsInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(resources.weatherBins->Get())
                    .setOffset(0)
                    .setRange(vk::WholeSize);
            const auto cellsInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(resources.weatherCells->Get())
                    .setOffset(0)
                    .setRange(vk::WholeSize);
            const auto writes = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(resources.weatherSet)
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setDescriptorCount(1)
                    .setImageInfo(rawInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(resources.weatherSet)
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setDescriptorCount(1)
                    .setImageInfo(mapInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(resources.weatherSet)
                    .setDstBinding(2)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(binsInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(resources.weatherSet)
                    .setDstBinding(3)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(cellsInfo),
            };
            vkDevice.updateDescriptorSets(
                static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                nullptr);
        }

        const auto weatherPush =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(sizeof(CloudWeatherPush));
        resources.weatherPipelineLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(weatherLayouts)
                .setPushConstantRanges(weatherPush));

        auto weatherShader = loadShader("Volumetric/cloud_weather.comp.spv");
        auto weatherStage =
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eCompute)
                .setModule(weatherShader->Get())
                .setPName("main");
        resources.weatherPipeline =
            vkDevice
                .createComputePipeline(
                    mDevice->GetPipelineCache(),
                    vk::ComputePipelineCreateInfo()
                        .setStage(weatherStage)
                        .setLayout(resources.weatherPipelineLayout))
                .value;
        vkDevice.destroyShaderModule(weatherShader->Get());

        // Repeat: the map is one 64 km period, wrapped over the sky.
        resources.weatherSampler = vkDevice.createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eRepeat)
                .setAddressModeV(vk::SamplerAddressMode::eRepeat)
                .setAddressModeW(vk::SamplerAddressMode::eRepeat));

        // Repeat addressing: the volumes tile over the sky.
        resources.noiseSampler = vkDevice.createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eRepeat)
                .setAddressModeV(vk::SamplerAddressMode::eRepeat)
                .setAddressModeW(vk::SamplerAddressMode::eRepeat));

        CloudUniforms zero {};
        for (std::uint32_t frame = 0; frame < frameCount; ++frame)
        {
            resources.uniformBuffers.push_back(
                BufferBuilder(mDevice)
                    .SetUsage(BufferUsage::Uniform)
                    .SetSize(sizeof(CloudUniforms))
                    .SetData(&zero)
                    .Build());

            const auto& set = resources.sceneSets[frame];
            const auto  bufferInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(resources.uniformBuffers.back()->Get())
                    .setOffset(0)
                    .setRange(sizeof(CloudUniforms));
            const auto shapeInfo =
                vk::DescriptorImageInfo()
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setImageView(resources.shape->GetImageView())
                    .setSampler(resources.noiseSampler);
            const auto detailInfo =
                vk::DescriptorImageInfo()
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setImageView(resources.detail->GetImageView())
                    .setSampler(resources.noiseSampler);
            const auto writes = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(bufferInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(2)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(shapeInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(3)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(detailInfo),
            };
            vkDevice.updateDescriptorSets(
                static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                nullptr);

            // Weather map, sampled by the march (binding 4). The image is
            // never re-created, so this write stays valid across rebuilds.
            const auto weatherInfo =
                vk::DescriptorImageInfo()
                    .setImageLayout(vk::ImageLayout::eGeneral)
                    .setImageView(resources.weatherMap->GetImageView())
                    .setSampler(resources.weatherSampler);
            vkDevice.updateDescriptorSets(
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(4)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(weatherInfo),
                nullptr);
        }

        return skr::MakeArc<CloudPass>(
            mDevice, std::move(resources), frameCount);
    }
} // namespace FREYA_NAMESPACE
