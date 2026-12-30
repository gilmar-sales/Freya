#include "Freya/Builders/IndirectDrawSystemBuilder.hpp"

#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Gpu/HiZPyramid.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
    namespace
    {
        vk::Pipeline createComputePipeline(const skr::Arc<Device>& device,
                                           vk::PipelineLayout      layout,
                                           vk::ShaderModule        module)
        {
            const auto stage =
                vk::PipelineShaderStageCreateInfo()
                    .setStage(vk::ShaderStageFlagBits::eCompute)
                    .setModule(module)
                    .setPName("main");
            return device->Get()
                .createComputePipeline(
                    device->GetPipelineCache(),
                    vk::ComputePipelineCreateInfo().setStage(stage).setLayout(
                        layout))
                .value;
        }
    } // namespace

    IndirectDrawSystemBuilder::IndirectDrawSystemBuilder(
        const skr::Arc<Device>&                      device,
        const skr::Arc<PhysicalDevice>&              physicalDevice,
        const skr::Arc<CommandPool>&                 commandPool,
        const skr::Arc<MeshPool>&                    meshPool,
        const skr::Arc<MaterialDescriptorResources>& materials,
        const skr::Arc<WindowOptions>&               freyaOptions,
        const skr::Arc<EngineOptions>&               engineOptions,
        const skr::Arc<skr::ServiceProvider>&        serviceProvider) :
        mDevice(device), mPhysicalDevice(physicalDevice),
        mCommandPool(commandPool), mMeshPool(meshPool), mMaterials(materials),
        mWindowOptions(freyaOptions), mEngineOptions(engineOptions),
        mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<IndirectDrawSystem> IndirectDrawSystemBuilder::Build()
    {
        const auto& root = mEngineOptions->shaderRoot;
        auto        shaderBuilder =
            mServiceProvider->GetService<ShaderModuleBuilder>();

        auto cullShader =
            shaderBuilder->SetFilePath(root + "/GpuDriven/CullFrustum.comp.spv")
                .Build();
        auto expandShader =
            shaderBuilder
                ->SetFilePath(root + "/GpuDriven/ExpandTransforms.comp.spv")
                .Build();
        auto hizCopyShader =
            shaderBuilder
                ->SetFilePath(root + "/GpuDriven/HiZCopyDepth.comp.spv")
                .Build();
        auto hizReduceShader =
            shaderBuilder->SetFilePath(root + "/GpuDriven/HiZReduce.comp.spv")
                .Build();

        const auto cullBindings = std::array {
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
            // 3/4 (source/compact transforms) retired: cull lists hold only
            // indirect commands whose firstInstance indexes the frame's
            // InstanceTransform array.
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
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            // Impostor table, draw command and survivors.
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
            vk::DescriptorSetLayoutBinding()
                .setBinding(10)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            // Visible static slots; the dynamic offset picks the view.
            vk::DescriptorSetLayoutBinding()
                .setBinding(11)
                .setDescriptorType(vk::DescriptorType::eStorageBufferDynamic)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };

        const auto expandBindings = std::array {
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
        };

        const auto cullSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(cullBindings));

        const auto expandSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(expandBindings));

        const auto cullPush =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(sizeof(CullPushConstants));

        const auto expandPush =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(sizeof(std::uint32_t) * 4);

        const auto cullPipelineLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(cullSetLayout)
                .setPushConstantRanges(cullPush));

        const auto expandPipelineLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(expandSetLayout)
                .setPushConstantRanges(expandPush));

        const auto cullPipeline = createComputePipeline(
            mDevice, cullPipelineLayout, cullShader->Get());
        const auto expandPipeline = createComputePipeline(
            mDevice, expandPipelineLayout, expandShader->Get());

        const auto frameCount = std::max(1u, mWindowOptions->frameCount);

        const auto cullSetsPerFrame = IndirectDrawSystem::kCullSetsPerFrame;
        const auto cullPoolSizes    = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(8 * frameCount * cullSetsPerFrame),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(frameCount * cullSetsPerFrame),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBufferDynamic)
                .setDescriptorCount(frameCount * cullSetsPerFrame),
        };
        const auto cullDescriptorPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizes(cullPoolSizes)
                .setMaxSets(frameCount * cullSetsPerFrame));

        std::vector<vk::DescriptorSetLayout> cullLayouts(
            frameCount * cullSetsPerFrame, cullSetLayout);
        auto cullDescriptorSets = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(cullDescriptorPool)
                .setSetLayouts(cullLayouts));

        const auto expandPoolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(4 * frameCount),
        };
        const auto expandDescriptorPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizes(expandPoolSizes)
                .setMaxSets(frameCount));

        std::vector<vk::DescriptorSetLayout> expandLayouts(
            frameCount, expandSetLayout);
        auto expandDescriptorSets = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(expandDescriptorPool)
                .setSetLayouts(expandLayouts));

        const auto copyBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        const auto reduceBindings = std::array {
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
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };

        const auto copySetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(copyBindings));
        const auto reduceSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(reduceBindings));

        const auto hizPush =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(sizeof(std::uint32_t) * 4);

        const auto copyLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(copySetLayout)
                .setPushConstantRanges(hizPush));
        const auto reduceLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(reduceSetLayout)
                .setPushConstantRanges(hizPush));

        const auto copyPipeline =
            createComputePipeline(mDevice, copyLayout, hizCopyShader->Get());
        const auto reducePipeline = createComputePipeline(
            mDevice, reduceLayout, hizReduceShader->Get());

        const auto hizPoolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(
                    frameCount +
                    frameCount * (HiZPyramid::kMaxMipLevels - 1) * 3),
        };
        const auto hizPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizes(hizPoolSizes)
                .setMaxSets(
                    frameCount + frameCount * (HiZPyramid::kMaxMipLevels - 1)));

        const auto depthSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eNearest)
                .setMinFilter(vk::Filter::eNearest)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
                .setMinLod(0.0f)
                .setMaxLod(16.0f));

        auto hiz = skr::MakeArc<HiZPyramid>(
            mDevice, copyPipeline, copyLayout, reducePipeline, reduceLayout,
            copySetLayout, reduceSetLayout, hizPool, depthSampler, frameCount);

        auto&      vkDevice = mDevice->Get();
        const auto fallbackInfo =
            vk::ImageCreateInfo()
                .setImageType(vk::ImageType::e2D)
                .setFormat(vk::Format::eR32Sfloat)
                .setExtent({ 1, 1, 1 })
                .setMipLevels(1)
                .setArrayLayers(1)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setTiling(vk::ImageTiling::eOptimal)
                .setUsage(vk::ImageUsageFlagBits::eSampled |
                          vk::ImageUsageFlagBits::eTransferDst)
                .setSharingMode(vk::SharingMode::eExclusive)
                .setInitialLayout(vk::ImageLayout::eUndefined);
        auto& allocator = mDevice->GetAllocator();
        assert(allocator && "Device has no VMA MemoryAllocator.");
        const auto rawInfo = static_cast<VkImageCreateInfo>(fallbackInfo);
        const auto created = allocator->CreateImage(rawInfo, 0.5f);
        auto fallbackImage = vk::Image(static_cast<VkImage>(created.image));
        auto fallbackMem   = created.allocation;
        auto fallbackView  = vkDevice.createImageView(
            vk::ImageViewCreateInfo()
                .setImage(fallbackImage)
                .setViewType(vk::ImageViewType::e2D)
                .setFormat(vk::Format::eR32Sfloat)
                .setSubresourceRange(
                    vk::ImageSubresourceRange()
                        .setAspectMask(vk::ImageAspectFlagBits::eColor)
                        .setBaseMipLevel(0)
                        .setLevelCount(1)
                        .setBaseArrayLayer(0)
                        .setLayerCount(1)));

        {
            constexpr auto beginInfo = vk::CommandBufferBeginInfo().setFlags(
                vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
            const auto cmd = mCommandPool->CreateCommandBuffer();
            cmd.begin(beginInfo);
            const auto range =
                vk::ImageSubresourceRange()
                    .setAspectMask(vk::ImageAspectFlagBits::eColor)
                    .setBaseMipLevel(0)
                    .setLevelCount(1)
                    .setBaseArrayLayer(0)
                    .setLayerCount(1);

            const auto toTransfer =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eUndefined)
                    .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
                    .setSrcAccessMask({})
                    .setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
                    .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setImage(fallbackImage)
                    .setSubresourceRange(range);
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                vk::PipelineStageFlagBits::eTransfer, {}, 0,
                                nullptr, 0, nullptr, 1, &toTransfer);
            const auto clearValue =
                vk::ClearColorValue().setFloat32({ 1.0f, 1.0f, 1.0f, 1.0f });
            cmd.clearColorImage(fallbackImage,
                                vk::ImageLayout::eTransferDstOptimal,
                                clearValue, range);
            const auto toReadOnly =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eTransferDstOptimal)
                    .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                    .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                    .setImage(fallbackImage)
                    .setSubresourceRange(range);
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                vk::PipelineStageFlagBits::eComputeShader, {},
                                0, nullptr, 0, nullptr, 1, &toReadOnly);
            cmd.end();
            const auto submit =
                vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(
                    &cmd);
            mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(), submit);
            mCommandPool->FreeCommandBuffer(cmd);
        }

        auto fallbackImageArc =
            skr::MakeArc<Image>(mDevice, fallbackImage, fallbackView,
                                fallbackMem, vk::Format::eR32Sfloat, 1);

        for (const auto& shader :
             { cullShader, expandShader, hizCopyShader, hizReduceShader })
            mDevice->Get().destroyShaderModule(shader->Get());

        return skr::MakeArc<IndirectDrawSystem>(
            mDevice, mCommandPool, mMeshPool, mMaterials, frameCount,
            cullPipeline, cullPipelineLayout, cullSetLayout, cullDescriptorPool,
            std::move(cullDescriptorSets), expandPipeline, expandPipelineLayout,
            expandSetLayout, expandDescriptorPool,
            std::move(expandDescriptorSets), std::move(hiz),
            std::move(fallbackImageArc));
    }
} // namespace FREYA_NAMESPACE
