#include "Freya/Core/Passes/VolumetricPass.hpp"

#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"

#include <algorithm>
#include <array>

namespace FREYA_NAMESPACE
{
    namespace
    {
        // vol_scatter.comp runs one invocation per slice in a 64-slice
        // workgroup, so the slice count is fixed at compile time.
        static_assert(kVolumetricSlices == 64,
                      "vol_scatter.comp assumes a 64-slice workgroup");

        constexpr vk::Format kVolumeFormat = vk::Format::eR16G16B16A16Sfloat;

        /// Push constants of vol_scatter.comp (VolumePush). 64 bytes.
        struct VolumePush
        {
            float grid[4];   ///< columns x, rows y, slices z, near w
            float range[4];  ///< far x, anisotropy y, sun z, ambient w
            float medium[4]; ///< density x, height falloff y, base height z
            float ambient[4]; ///< ambient rgb
        };
        static_assert(sizeof(VolumePush) == 64,
                      "VolumePush must match VolumePush in vol_scatter.comp");
    } // namespace

    VolumetricPass::VolumetricPass(const skr::Arc<Device>& device,
                                   VolumetricResources     resources,
                                   std::uint32_t           frameCount) :
        mDevice(device), mResources(std::move(resources)),
        mFrameCount(frameCount), mSampler(mResources.sampler),
        mInitialized(frameCount, false)
    {
    }

    VolumetricPass::~VolumetricPass()
    {
        mDevice->WaitIdle();
        mVolumes.clear();

        auto& vkDevice = mDevice->Get();
        vkDevice.destroySampler(mSampler);
        vkDevice.destroyDescriptorPool(mResources.descriptorPool);
        vkDevice.destroyDescriptorSetLayout(mResources.volumeSetLayout);
        vkDevice.destroyPipeline(mResources.pipeline);
        vkDevice.destroyPipelineLayout(mResources.pipelineLayout);
    }

    void VolumetricPass::Resize(const vk::Extent2D renderExtent,
                                const bool         enabled)
    {
        // Off keeps a 1 x 1 x 1 volume, so the lighting binding stays valid
        // at a negligible size.
        const glm::uvec3 target = enabled
                                      ? glm::uvec3(
                                            VolumetricGridAxis(
                                                renderExtent.width,
                                                kVolumetricTilePixels),
                                            VolumetricGridAxis(
                                                renderExtent.height,
                                                kVolumetricTilePixels),
                                            kVolumetricSlices)
                                      : glm::uvec3(1, 1, 1);
        if (!mVolumes.empty() && target == mSize)
            return;

        createVolumes(target);
    }

    void VolumetricPass::createVolumes(const glm::uvec3 size)
    {
        mDevice->WaitIdle();
        destroyVolumes();
        mSize = size;

        auto& vkDevice = mDevice->Get();
        auto& allocator = mDevice->GetAllocator();

        mVolumes.reserve(mFrameCount);
        for (std::uint32_t frame = 0; frame < mFrameCount; ++frame)
        {
            VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            info.imageType     = VK_IMAGE_TYPE_3D;
            info.format        = static_cast<VkFormat>(kVolumeFormat);
            info.extent        = { size.x, size.y, size.z };
            info.mipLevels     = 1;
            info.arrayLayers   = 1;
            info.samples       = VK_SAMPLE_COUNT_1_BIT;
            info.tiling        = VK_IMAGE_TILING_OPTIMAL;
            info.usage         = VK_IMAGE_USAGE_STORAGE_BIT |
                         VK_IMAGE_USAGE_SAMPLED_BIT |
                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

            const auto created = allocator->CreateImage(info, 1.0f);
            const auto image   = vk::Image(static_cast<VkImage>(created.image));

            const auto viewInfo =
                vk::ImageViewCreateInfo()
                    .setImage(image)
                    .setViewType(vk::ImageViewType::e3D)
                    .setFormat(kVolumeFormat)
                    .setSubresourceRange(
                        vk::ImageSubresourceRange()
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setBaseMipLevel(0)
                            .setLevelCount(1)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1));
            const auto view = vkDevice.createImageView(viewInfo);

            mVolumes.push_back(skr::MakeArc<Image>(
                mDevice, image, view, created.allocation, kVolumeFormat, 1));

            // Storage binding of this frame's set (vol_scatter.comp set 1).
            const auto imageInfo = vk::DescriptorImageInfo()
                                       .setImageView(view)
                                       .setImageLayout(vk::ImageLayout::eGeneral);
            const auto write = vk::WriteDescriptorSet()
                                   .setDstSet(mResources.volumeSets[frame])
                                   .setDstBinding(0)
                                   .setDescriptorType(
                                       vk::DescriptorType::eStorageImage)
                                   .setDescriptorCount(1)
                                   .setImageInfo(imageInfo);
            vkDevice.updateDescriptorSets(write, nullptr);
        }

        std::fill(mInitialized.begin(), mInitialized.end(), false);
    }

    void VolumetricPass::destroyVolumes()
    {
        mVolumes.clear();
    }

    skr::Arc<Image> VolumetricPass::GetOutputImage(
        const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mVolumes.size())
            return {};
        return mVolumes[frameIndex];
    }

    vk::ImageView VolumetricPass::GetOutputView(const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mVolumes.size())
            return vk::ImageView {};
        return mVolumes[frameIndex]->GetImageView();
    }

    void VolumetricPass::Execute(const skr::Arc<CommandPool>& commandPool,
                                 const std::uint32_t          frameIndex,
                                 const vk::DescriptorSet      lightingSet,
                                 const VolumetricParams&      params)
    {
        if (frameIndex >= mVolumes.size() || !commandPool)
            return;

        auto       commandBuffer = commandPool->GetCommandBuffer();
        const auto volumeImage   = mVolumes[frameIndex]->GetImage();
        const auto subresource =
            vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setBaseMipLevel(0)
                .setLevelCount(1)
                .setBaseArrayLayer(0)
                .setLayerCount(1);

        // The volume is written and read in GENERAL. Once per frame slot, its
        // first use moves it out of UNDEFINED, so sampling it while the
        // feature is off stays valid.
        if (!mInitialized[frameIndex])
        {
            auto init = vk::ImageMemoryBarrier()
                            .setOldLayout(vk::ImageLayout::eUndefined)
                            .setNewLayout(vk::ImageLayout::eGeneral)
                            .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                            .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                            .setImage(volumeImage)
                            .setSubresourceRange(subresource)
                            .setSrcAccessMask({})
                            .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                              vk::AccessFlagBits::eShaderWrite);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eTopOfPipe,
                vk::PipelineStageFlagBits::eComputeShader |
                    vk::PipelineStageFlagBits::eFragmentShader,
                {}, 0, nullptr, 0, nullptr, 1, &init);
            mInitialized[frameIndex] = true;
        }

        if (!params.enabled)
            return;

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::Volumetric);

        // The VSM pages and light buffers written earlier this frame must be
        // visible to the compute reads.
        auto inputs = vk::MemoryBarrier()
                          .setSrcAccessMask(vk::AccessFlagBits::eMemoryWrite)
                          .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                            vk::AccessFlagBits::eUniformRead);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eAllCommands,
            vk::PipelineStageFlagBits::eComputeShader, {}, 1, &inputs, 0,
            nullptr, 0, nullptr);

        const auto sets = std::array {
            lightingSet,
            mResources.volumeSets[frameIndex],
        };
        commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute,
                                   mResources.pipeline);
        commandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                         mResources.pipelineLayout, 0,
                                         static_cast<std::uint32_t>(sets.size()),
                                         sets.data(), 0, nullptr);

        const float farZ = VolumetricFarDepth(params.farZ);
        VolumePush  push {};
        push.grid[0]    = static_cast<float>(mSize.x);
        push.grid[1]    = static_cast<float>(mSize.y);
        push.grid[2]    = static_cast<float>(mSize.z);
        push.grid[3]    = kVolumetricNear;
        push.range[0]   = farZ;
        push.range[1]   = params.anisotropy;
        push.range[2]   = params.sunStrength;
        push.range[3]   = params.ambientStrength;
        push.medium[0] = params.density;
        push.medium[1] = params.heightFalloff;
        push.medium[2] = params.baseHeight;
        push.medium[3] = 0.0f;
        push.ambient[0] = params.ambientColor.r;
        push.ambient[1] = params.ambientColor.g;
        push.ambient[2] = params.ambientColor.b;
        push.ambient[3] = 0.0f;
        commandBuffer.pushConstants(mResources.pipelineLayout,
                                    vk::ShaderStageFlagBits::eCompute, 0,
                                    sizeof(push), &push);

        // One workgroup per froxel column (64 slices each).
        commandBuffer.dispatch(mSize.x, mSize.y, 1);

        // Lighting samples the volume in the fragment stage.
        auto ready = vk::ImageMemoryBarrier()
                         .setOldLayout(vk::ImageLayout::eGeneral)
                         .setNewLayout(vk::ImageLayout::eGeneral)
                         .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                         .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                         .setImage(volumeImage)
                         .setSubresourceRange(subresource)
                         .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                         .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eFragmentShader, {}, 0, nullptr, 0,
            nullptr, 1, &ready);

        mDevice->EndDebugLabel(commandBuffer);
    }
} // namespace FREYA_NAMESPACE
