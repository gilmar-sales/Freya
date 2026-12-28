#include "Freya/Core/Passes/CloudPass.hpp"

#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"

#include <algorithm>
#include <array>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr vk::Format kOutputFormat = vk::Format::eR16G16B16A16Sfloat;
    } // namespace

    CloudPass::CloudPass(const skr::Arc<Device>& device,
                         CloudResources          resources,
                         const std::uint32_t     frameCount) :
        mDevice(device), mResources(std::move(resources)),
        mFrameCount(frameCount), mInitialized(frameCount, false)
    {
    }

    CloudPass::~CloudPass()
    {
        mDevice->WaitIdle();
        mOutputs.clear();

        auto& vkDevice = mDevice->Get();
        vkDevice.destroySampler(mResources.weatherSampler);
        vkDevice.destroySampler(mResources.noiseSampler);
        vkDevice.destroyDescriptorPool(mResources.descriptorPool);
        vkDevice.destroyPipeline(mResources.weatherPipeline);
        vkDevice.destroyPipelineLayout(mResources.weatherPipelineLayout);
        vkDevice.destroyDescriptorSetLayout(mResources.weatherSetLayout);
        vkDevice.destroyDescriptorSetLayout(mResources.sceneSetLayout);
        vkDevice.destroyDescriptorSetLayout(mResources.outputSetLayout);
        vkDevice.destroyPipeline(mResources.pipeline);
        vkDevice.destroyPipelineLayout(mResources.pipelineLayout);
    }

    void CloudPass::Resize(const vk::Extent2D renderExtent)
    {
        const vk::Extent2D target {
            std::max<std::uint32_t>(1u, (renderExtent.width + 1u) / 2u),
            std::max<std::uint32_t>(1u, (renderExtent.height + 1u) / 2u)
        };
        if (!mOutputs.empty() && target.width == mExtent.width &&
            target.height == mExtent.height)
            return;

        createOutputs(target);
    }

    void CloudPass::createOutputs(const vk::Extent2D extent)
    {
        mDevice->WaitIdle();
        mOutputs.clear();
        mExtent = extent;

        auto& vkDevice  = mDevice->Get();
        auto& allocator = mDevice->GetAllocator();

        mOutputs.reserve(mFrameCount);
        for (std::uint32_t frame = 0; frame < mFrameCount; ++frame)
        {
            VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            info.imageType   = VK_IMAGE_TYPE_2D;
            info.format      = static_cast<VkFormat>(kOutputFormat);
            info.extent      = { extent.width, extent.height, 1 };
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
                    .setFormat(kOutputFormat)
                    .setSubresourceRange(
                        vk::ImageSubresourceRange()
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setBaseMipLevel(0)
                            .setLevelCount(1)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1));
            const auto view = vkDevice.createImageView(viewInfo);

            mOutputs.push_back(skr::MakeArc<Image>(
                mDevice, image, view, created.allocation, kOutputFormat, 1));

            // Storage binding of this frame's output set (cloud_march.comp
            // set 1).
            const auto imageInfo =
                vk::DescriptorImageInfo().setImageView(view).setImageLayout(
                    vk::ImageLayout::eGeneral);
            const auto write =
                vk::WriteDescriptorSet()
                    .setDstSet(mResources.outputSets[frame])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setDescriptorCount(1)
                    .setImageInfo(imageInfo);
            vkDevice.updateDescriptorSets(write, nullptr);
        }

        std::fill(mInitialized.begin(), mInitialized.end(), false);
    }

    skr::Arc<Image> CloudPass::GetOutputImage(
        const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mOutputs.size())
            return {};
        return mOutputs[frameIndex];
    }

    void CloudPass::rebuildWeather(const skr::Arc<CommandPool>& commandPool,
                                   const CloudUniforms&         uniforms)
    {
        // Frames in flight may still sample the map: idle the device before
        // the images and the histogram are rewritten. Rare, so no ring.
        mDevice->WaitIdle();

        constexpr std::uint32_t kSize     = 1024u; // texels per side
        constexpr std::uint32_t kLocal    = 16u;   // local size of the shader
        constexpr std::uint32_t kBinCount = 1024u;
        const auto&             res       = mResources;
        const auto              binsBytes = kBinCount * sizeof(std::uint32_t);

        CloudWeatherPush push {
            { uniforms.distribution.x, uniforms.distribution.y,
              uniforms.distribution.z, uniforms.distribution.w },
            static_cast<std::uint32_t>(uniforms.weather.y + 0.5f),
            0u,
        };

        auto commandBuffer = commandPool->CreateCommandBuffer();
        commandBuffer.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

        // Every pass is ordered after the previous one through a full memory
        // barrier. The images are fully rewritten, so UNDEFINED is valid.
        const auto fullBarrier = [&commandBuffer]() {
            const auto memory =
                vk::MemoryBarrier()
                    .setSrcAccessMask(vk::AccessFlagBits::eMemoryWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eMemoryRead |
                                      vk::AccessFlagBits::eMemoryWrite);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eAllCommands, {}, 1, &memory, 0,
                nullptr, 0, nullptr);
        };

        const auto subresource =
            vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setBaseMipLevel(0)
                .setLevelCount(1)
                .setBaseArrayLayer(0)
                .setLayerCount(1);
        const std::array<vk::Image, 2> images {
            res.weatherRaw->GetImage(),
            res.weatherMap->GetImage(),
        };
        std::array<vk::ImageMemoryBarrier, 2> toGeneral {};
        for (std::size_t i = 0; i < images.size(); ++i)
            toGeneral[i] =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eUndefined)
                    .setNewLayout(vk::ImageLayout::eGeneral)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setImage(images[i])
                    .setSubresourceRange(subresource)
                    .setSrcAccessMask({})
                    .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                      vk::AccessFlagBits::eShaderWrite);
        commandBuffer.pipelineBarrier(
            vk::PipelineStageFlagBits::eTopOfPipe,
            vk::PipelineStageFlagBits::eAllCommands, {}, 0, nullptr, 0, nullptr,
            static_cast<std::uint32_t>(toGeneral.size()), toGeneral.data());

        commandBuffer.fillBuffer(res.weatherBins->Get(), 0, binsBytes, 0u);
        fullBarrier();

        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eCompute, res.weatherPipeline);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, res.weatherPipelineLayout, 0, 1,
            &res.weatherSet, 0, nullptr);
        for (std::uint32_t mode = 0; mode < 4; ++mode)
        {
            push.mode = mode;
            commandBuffer.pushConstants(
                res.weatherPipelineLayout, vk::ShaderStageFlagBits::eCompute, 0,
                sizeof(push), &push);
            // Mode 0 is one workgroup of 16 x 16 parent cells.
            const auto groups = mode == 0 ? 1u : kSize / kLocal;
            commandBuffer.dispatch(groups, groups, 1);
            fullBarrier();
        }
        commandBuffer.end();

        const auto submitInfo =
            vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(
                &commandBuffer);
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(), submitInfo);
        commandPool->FreeCommandBuffer(commandBuffer);

        mWeatherDistribution = {
            uniforms.distribution.x, uniforms.distribution.y,
            uniforms.distribution.z, uniforms.distribution.w
        };
        mWeatherSeed  = push.seed;
        mWeatherBuilt = true;
    }

    void CloudPass::Execute(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t frameIndex, const vk::ImageView depthView,
        const vk::Sampler depthSampler, const CloudUniforms& uniforms)
    {
        if (frameIndex >= mOutputs.size() || !commandPool || !depthView)
            return;

        // The weather map depends on the distribution and the seed only.
        // Coverage, regions and drift change every frame and never rebuild it.
        const std::array<float, 4> distribution {
            uniforms.distribution.x, uniforms.distribution.y,
            uniforms.distribution.z, uniforms.distribution.w
        };
        const auto seed = static_cast<std::uint32_t>(uniforms.weather.y + 0.5f);
        if (!mWeatherBuilt || distribution != mWeatherDistribution ||
            seed != mWeatherSeed)
            rebuildWeather(commandPool, uniforms);

        CloudUniforms params = uniforms;
        params.outputSize =
            Vec4(static_cast<float>(mExtent.width),
                 static_cast<float>(mExtent.height), 0.0f, 0.0f);
        mResources.uniformBuffers[frameIndex]->Copy(
            &params, sizeof(CloudUniforms));

        // Depth is read where this frame's sky test happens. Written per
        // frame: the frame's fence has signalled, so its set is idle.
        const auto depthInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setImageView(depthView)
                .setSampler(depthSampler);
        const auto depthWrite =
            vk::WriteDescriptorSet()
                .setDstSet(mResources.sceneSets[frameIndex])
                .setDstBinding(1)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(depthInfo);
        mDevice->Get().updateDescriptorSets(depthWrite, nullptr);

        auto       commandBuffer = commandPool->GetCommandBuffer();
        const auto outputImage   = mOutputs[frameIndex]->GetImage();
        const auto subresource =
            vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setBaseMipLevel(0)
                .setLevelCount(1)
                .setBaseArrayLayer(0)
                .setLayerCount(1);

        // GENERAL for writes and reads. The first use of a frame's output
        // leaves UNDEFINED, so sampling it while the feature runs is valid.
        if (!mInitialized[frameIndex])
        {
            auto init =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eUndefined)
                    .setNewLayout(vk::ImageLayout::eGeneral)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setImage(outputImage)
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

        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::Clouds);

        // Depth and the uniform buffer were written earlier this frame.
        auto inputs = vk::MemoryBarrier()
                          .setSrcAccessMask(vk::AccessFlagBits::eMemoryWrite)
                          .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                            vk::AccessFlagBits::eUniformRead);
        commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                      vk::PipelineStageFlagBits::eComputeShader,
                                      {}, 1, &inputs, 0, nullptr, 0, nullptr);

        const auto sets = std::array {
            mResources.sceneSets[frameIndex],
            mResources.outputSets[frameIndex],
        };
        commandBuffer.bindPipeline(
            vk::PipelineBindPoint::eCompute, mResources.pipeline);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, mResources.pipelineLayout, 0,
            static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);

        // 8 x 8 texels per workgroup (matches cloud_march.comp).
        commandBuffer.dispatch(
            (mExtent.width + 7u) / 8u, (mExtent.height + 7u) / 8u, 1);

        // Composite samples the output in the fragment stage.
        auto ready =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eGeneral)
                .setNewLayout(vk::ImageLayout::eGeneral)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(outputImage)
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
