#include "Freya/Core/Lighting/IblBaker.hpp"

#include "Freya/Builders/CommandPoolBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr auto kFormat = vk::Format::eR16G16B16A16Sfloat;

        vk::ImageSubresourceRange Mips(const std::uint32_t base,
                                       const std::uint32_t count)
        {
            return { vk::ImageAspectFlagBits::eColor, base, count, 0, 6 };
        }

        vk::ImageView CreateView(
            const skr::Arc<Device>& device, const vk::Image image,
            const vk::ImageViewType type, const std::uint32_t baseMip,
            const std::uint32_t mipCount)
        {
            return device->Get().createImageView(
                vk::ImageViewCreateInfo()
                    .setImage(image)
                    .setViewType(type)
                    .setFormat(kFormat)
                    .setSubresourceRange(Mips(baseMip, mipCount)));
        }

        /// A cube map with a full mip chain, its view covering all of it.
        skr::Arc<Image> CreateCube(const skr::Arc<Device>& device,
                                   const std::uint32_t     size)
        {
            const auto mips = static_cast<std::uint32_t>(std::bit_width(size));

            VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            info.flags       = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
            info.imageType   = VK_IMAGE_TYPE_2D;
            info.format      = static_cast<VkFormat>(kFormat);
            info.extent      = { size, size, 1 };
            info.mipLevels   = mips;
            info.arrayLayers = 6;
            info.samples     = VK_SAMPLE_COUNT_1_BIT;
            info.tiling      = VK_IMAGE_TILING_OPTIMAL;
            info.usage =
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

            const auto created =
                device->GetAllocator()->CreateImage(info, 1.0f);
            const auto image = vk::Image(static_cast<VkImage>(created.image));

            return skr::MakeArc<Image>(
                device, image,
                CreateView(device, image, vk::ImageViewType::eCube, 0, mips),
                created.allocation, kFormat, mips);
        }

        void Transition(const vk::CommandBuffer commands, const vk::Image image,
                        const std::uint32_t   baseMip,
                        const std::uint32_t   mipCount,
                        const vk::ImageLayout from, const vk::ImageLayout to)
        {
            const auto barrier =
                vk::ImageMemoryBarrier()
                    .setOldLayout(from)
                    .setNewLayout(to)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setImage(image)
                    .setSubresourceRange(Mips(baseMip, mipCount))
                    .setSrcAccessMask(vk::AccessFlagBits::eMemoryWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eMemoryRead |
                                      vk::AccessFlagBits::eMemoryWrite);
            commands.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                     vk::PipelineStageFlagBits::eAllCommands,
                                     {}, nullptr, nullptr, barrier);
        }

        std::uint32_t Groups(const std::uint32_t size)
        {
            return (size + 7) / 8;
        }
    } // namespace

    IblBaker::IblBaker(const skr::Arc<Device>&               device,
                       const skr::Arc<skr::ServiceProvider>& serviceProvider,
                       const std::string&                    shaderRoot) :
        mDevice(device), mServiceProvider(serviceProvider),
        mShaderRoot(shaderRoot)
    {
    }

    skr::Arc<Image> IblBaker::CreateEmpty(const std::uint32_t faceSize)
    {
        const auto cube = CreateCube(mDevice, faceSize);
        const auto commandPool =
            mServiceProvider->GetService<CommandPoolBuilder>()
                ->SetCount(1)
                .Build();
        const auto commands = commandPool->CreateCommandBuffer();
        commands.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        const auto all = cube->GetMipLevels();
        Transition(commands, cube->GetImage(), 0, all,
                   vk::ImageLayout::eUndefined,
                   vk::ImageLayout::eTransferDstOptimal);
        commands.clearColorImage(
            cube->GetImage(), vk::ImageLayout::eTransferDstOptimal,
            vk::ClearColorValue(std::array { 0.0f, 0.0f, 0.0f, 1.0f }),
            Mips(0, all));
        Transition(commands, cube->GetImage(), 0, all,
                   vk::ImageLayout::eTransferDstOptimal,
                   vk::ImageLayout::eShaderReadOnlyOptimal);
        commands.end();
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(),
                               vk::SubmitInfo().setCommandBuffers(commands));
        commandPool->FreeCommandBuffer(commands);
        return cube;
    }

    void IblBaker::Bake(const skr::Arc<Image>& equirect,
                        const skr::Arc<Image>& target,
                        const std::uint32_t    faceSize)
    {
        auto& vkDevice = mDevice->Get();

        const auto source = CreateCube(mDevice, faceSize);
        const auto mips   = target->GetMipLevels();

        // The equirect wraps around the horizon.
        auto samplerInfo =
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eLinear)
                .setAddressModeU(vk::SamplerAddressMode::eRepeat)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
                .setMaxLod(VK_LOD_CLAMP_NONE);
        const auto sampler = vkDevice.createSampler(samplerInfo);

        const auto bindings = std::array {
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
        const auto setLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));
        const auto push = vk::PushConstantRange()
                              .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                              .setSize(sizeof(float));
        const auto pipelineLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(setLayout)
                .setPushConstantRanges(push));

        const auto createPipeline = [&](const std::string& path) {
            const auto shader =
                mServiceProvider->GetService<ShaderModuleBuilder>()
                    ->SetFilePath(mShaderRoot + "/" + path)
                    .Build();
            const auto pipeline =
                vkDevice
                    .createComputePipeline(
                        mDevice->GetPipelineCache(),
                        vk::ComputePipelineCreateInfo()
                            .setStage(
                                vk::PipelineShaderStageCreateInfo()
                                    .setStage(vk::ShaderStageFlagBits::eCompute)
                                    .setModule(shader->Get())
                                    .setPName("main"))
                            .setLayout(pipelineLayout))
                    .value;
            vkDevice.destroyShaderModule(shader->Get());
            return pipeline;
        };
        const auto resample = createPipeline("Ibl/equirect_to_cube.comp.spv");
        const auto prefilter =
            createPipeline("Ibl/prefilter_specular.comp.spv");

        // One set resamples into the source cube, one per mip prefilters.
        const std::uint32_t setCount  = 1 + mips;
        const auto          poolSizes = std::array {
            vk::DescriptorPoolSize(
                vk::DescriptorType::eCombinedImageSampler, setCount),
            vk::DescriptorPoolSize(vk::DescriptorType::eStorageImage, setCount),
        };
        const auto pool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                setCount));
        const std::vector setLayouts(setCount, setLayout);
        const auto        sets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(pool)
                .setSetLayouts(setLayouts));

        std::vector<vk::ImageView> storageViews;
        const auto                 writeSet =
            [&](const vk::DescriptorSet set, const vk::ImageView sampled,
                const vk::Image storage, const std::uint32_t mip) {
                storageViews.push_back(CreateView(
                    mDevice, storage, vk::ImageViewType::e2DArray, mip, 1));
                const auto input = vk::DescriptorImageInfo(
                    sampler, sampled, vk::ImageLayout::eShaderReadOnlyOptimal);
                const auto output = vk::DescriptorImageInfo(
                    nullptr, storageViews.back(), vk::ImageLayout::eGeneral);
                vkDevice.updateDescriptorSets(
                    { vk::WriteDescriptorSet()
                          .setDstSet(set)
                          .setDstBinding(0)
                          .setDescriptorType(
                              vk::DescriptorType::eCombinedImageSampler)
                          .setImageInfo(input),
                      vk::WriteDescriptorSet()
                          .setDstSet(set)
                          .setDstBinding(1)
                          .setDescriptorType(vk::DescriptorType::eStorageImage)
                          .setImageInfo(output) },
                    nullptr);
            };

        writeSet(sets[0], equirect->GetImageView(), source->GetImage(), 0);
        for (std::uint32_t mip = 0; mip < mips; ++mip)
            writeSet(sets[1 + mip], source->GetImageView(), target->GetImage(),
                     mip);

        const auto commandPool =
            mServiceProvider->GetService<CommandPoolBuilder>()
                ->SetCount(1)
                .Build();
        const auto commands = commandPool->CreateCommandBuffer();
        commands.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

        using Layout = vk::ImageLayout;

        Transition(commands, source->GetImage(), 0, mips, Layout::eUndefined,
                   Layout::eGeneral);
        Transition(commands, target->GetImage(), 0, mips, Layout::eUndefined,
                   Layout::eGeneral);

        commands.bindPipeline(vk::PipelineBindPoint::eCompute, resample);
        commands.bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                    pipelineLayout, 0, sets[0], nullptr);
        commands.dispatch(Groups(faceSize), Groups(faceSize), 6);

        // Source mip chain, the samples' prefilter.
        Transition(commands, source->GetImage(), 0, 1, Layout::eGeneral,
                   Layout::eTransferSrcOptimal);
        for (std::uint32_t mip = 1; mip < mips; ++mip)
        {
            const auto from = static_cast<std::int32_t>(faceSize >> (mip - 1));
            const auto to   = std::max(from / 2, 1);
            const auto blit =
                vk::ImageBlit()
                    .setSrcSubresource(
                        { vk::ImageAspectFlagBits::eColor, mip - 1, 0, 6 })
                    .setSrcOffsets(
                        { vk::Offset3D {}, vk::Offset3D { from, from, 1 } })
                    .setDstSubresource(
                        { vk::ImageAspectFlagBits::eColor, mip, 0, 6 })
                    .setDstOffsets(
                        { vk::Offset3D {}, vk::Offset3D { to, to, 1 } });
            commands.blitImage(source->GetImage(), Layout::eTransferSrcOptimal,
                               source->GetImage(), Layout::eGeneral, blit,
                               vk::Filter::eLinear);
            Transition(commands, source->GetImage(), mip, 1, Layout::eGeneral,
                       Layout::eTransferSrcOptimal);
        }
        Transition(commands, source->GetImage(), 0, mips,
                   Layout::eTransferSrcOptimal, Layout::eShaderReadOnlyOptimal);

        commands.bindPipeline(vk::PipelineBindPoint::eCompute, prefilter);
        for (std::uint32_t mip = 0; mip < mips; ++mip)
        {
            const float roughness = static_cast<float>(mip) /
                                    static_cast<float>(std::max(mips - 1, 1u));
            const auto  side      = std::max(faceSize >> mip, 1u);
            commands.bindDescriptorSets(
                vk::PipelineBindPoint::eCompute, pipelineLayout, 0,
                sets[1 + mip], nullptr);
            commands.pushConstants<float>(
                pipelineLayout, vk::ShaderStageFlagBits::eCompute, 0,
                roughness);
            commands.dispatch(Groups(side), Groups(side), 6);
        }
        Transition(commands, target->GetImage(), 0, mips, Layout::eGeneral,
                   Layout::eShaderReadOnlyOptimal);

        commands.end();
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(),
                               vk::SubmitInfo().setCommandBuffers(commands));
        commandPool->FreeCommandBuffer(commands);

        for (const auto view : storageViews)
            vkDevice.destroyImageView(view);
        vkDevice.destroyDescriptorPool(pool);
        vkDevice.destroyPipeline(resample);
        vkDevice.destroyPipeline(prefilter);
        vkDevice.destroyPipelineLayout(pipelineLayout);
        vkDevice.destroyDescriptorSetLayout(setLayout);
        vkDevice.destroySampler(sampler);
    }

} // namespace FREYA_NAMESPACE
