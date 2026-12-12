#include "Freya/Core/Upscale/XessUpscaler.hpp"

#if FREYA_HAS_XESS

    #include "Freya/Builders/ImageBuilder.hpp"
    #include "Freya/Core/Upscale/XessRuntime.hpp"
    #include "Freya/Core/Vulkan/Device.hpp"
    #include "Freya/Core/Vulkan/Instance.hpp"
    #include "Freya/Core/Vulkan/PhysicalDevice.hpp"

namespace FREYA_NAMESPACE
{
    namespace
    {
        xess_quality_settings_t ToXessQuality(const UpscalerQuality quality)
        {
            switch (quality)
            {
                case UpscalerQuality::NativeAA:
                    return XESS_QUALITY_SETTING_AA;
                case UpscalerQuality::UltraQualityPlus:
                    return XESS_QUALITY_SETTING_ULTRA_QUALITY_PLUS;
                case UpscalerQuality::UltraQuality:
                    return XESS_QUALITY_SETTING_ULTRA_QUALITY;
                case UpscalerQuality::Quality:
                    return XESS_QUALITY_SETTING_QUALITY;
                case UpscalerQuality::Balanced:
                    return XESS_QUALITY_SETTING_BALANCED;
                case UpscalerQuality::Performance:
                    return XESS_QUALITY_SETTING_PERFORMANCE;
                case UpscalerQuality::UltraPerformance:
                    return XESS_QUALITY_SETTING_ULTRA_PERFORMANCE;
            }
            return XESS_QUALITY_SETTING_QUALITY;
        }

        xess_vk_image_view_info ViewInfo(const skr::Arc<Image>&   image,
                                         const VkImageAspectFlags aspect,
                                         const Extent2D           extent)
        {
            xess_vk_image_view_info info {};
            info.imageView = static_cast<VkImageView>(image->GetImageView());
            info.image     = static_cast<VkImage>(image->GetImage());
            info.subresourceRange = { aspect, 0, 1, 0, 1 };
            info.format           = static_cast<VkFormat>(image->GetFormat());
            info.width            = extent.width;
            info.height           = extent.height;
            return info;
        }
    } // namespace

    XessUpscaler::XessUpscaler(const skr::Arc<Device>& device,
                               skr::ServiceProvider&   serviceProvider,
                               const bool              reverseZ,
                               const std::uint32_t     frameCount,
                               const UpscalerQuality   quality) :
        mDevice(device), mServiceProvider(&serviceProvider),
        mReverseZ(reverseZ), mFrameCount(frameCount == 0 ? 1 : frameCount),
        mQuality(quality)
    {
    }

    XessUpscaler::~XessUpscaler()
    {
        destroyContext();
    }

    void XessUpscaler::destroyContext()
    {
        const auto* api = XessRuntime::Entries();
        if (mContext && api)
            api->destroyContext(mContext);
        mContext      = nullptr;
        mResetHistory = true;
    }

    void XessUpscaler::Resize(const Extent2D renderExtent,
                              const Extent2D outputExtent)
    {
        destroyContext();
        mRenderExtent = renderExtent;
        mOutputExtent = outputExtent;
        mOutputs.clear();

        const auto* api = XessRuntime::Entries();
        if (!api || !mDevice || !mDevice->Get())
            return;

        const auto instance = mServiceProvider->GetService<Instance>();
        const auto vkDevice = static_cast<VkDevice>(mDevice->Get());
        const auto physical =
            static_cast<VkPhysicalDevice>(mDevice->GetPhysicalDevice()->Get());
        const auto vkInstance = static_cast<VkInstance>(instance->Get());

        if (api->createContext(vkInstance, physical, vkDevice, &mContext) !=
            XESS_RESULT_SUCCESS)
        {
            mContext = nullptr;
            return;
        }

        // The scene must render at the size XeSS expects for this quality.
        xess_2d_t output { outputExtent.width, outputExtent.height };
        xess_2d_t optimalInput {};
        xess_2d_t minInput {};
        xess_2d_t maxInput {};
        if (api->optimalInputResolution(mContext, &output,
                                        ToXessQuality(mQuality), &optimalInput,
                                        &minInput, &maxInput) !=
                XESS_RESULT_SUCCESS ||
            optimalInput.x != renderExtent.width ||
            optimalInput.y != renderExtent.height)
        {
            destroyContext();
            return;
        }

        xess_vk_init_params_t params {};
        params.outputResolution = output;
        params.qualitySetting   = ToXessQuality(mQuality);
        params.initFlags =
            mReverseZ ? XESS_INIT_FLAG_INVERTED_DEPTH : XESS_INIT_FLAG_NONE;
        if (api->init(mContext, &params) != XESS_RESULT_SUCCESS)
        {
            destroyContext();
            return;
        }

        // One output image per frame in flight, as for FSR.
        auto builder = mServiceProvider->GetService<ImageBuilder>();
        for (std::uint32_t i = 0; i < mFrameCount; ++i)
        {
            mOutputs.push_back(builder->SetUsage(ImageUsage::UpscaleOutput)
                                   .SetWidth(outputExtent.width)
                                   .SetHeight(outputExtent.height)
                                   .Build());
        }
    }

    Extent2D XessUpscaler::QueryRenderExtent(
        const Extent2D outputExtent, const UpscalerQuality quality) const
    {
        const auto* api = XessRuntime::Entries();
        if (!api || !mDevice || !mDevice->Get() || !mServiceProvider)
            return outputExtent;

        const auto instance = mServiceProvider->GetService<Instance>();
        const auto vkDevice = static_cast<VkDevice>(mDevice->Get());
        const auto physical =
            static_cast<VkPhysicalDevice>(mDevice->GetPhysicalDevice()->Get());
        const auto vkInstance = static_cast<VkInstance>(instance->Get());

        xess_context_handle_t context = nullptr;
        if (api->createContext(vkInstance, physical, vkDevice, &context) !=
                XESS_RESULT_SUCCESS ||
            !context)
            return outputExtent;

        xess_2d_t output { outputExtent.width, outputExtent.height };
        xess_2d_t optimal {};
        xess_2d_t minimal {};
        xess_2d_t maximal {};
        const auto result = api->optimalInputResolution(
            context, &output, ToXessQuality(quality), &optimal, &minimal,
            &maximal);
        api->destroyContext(context);
        if (result != XESS_RESULT_SUCCESS || optimal.x == 0 || optimal.y == 0)
            return outputExtent;
        return Extent2D { optimal.x, optimal.y };
    }

    std::uint32_t XessUpscaler::JitterPhaseCount(
        const Extent2D renderExtent, const Extent2D outputExtent) const
    {
        if (renderExtent.width == 0 || renderExtent.height == 0)
            return 0;
        const float scaleX =
            static_cast<float>(outputExtent.width) / renderExtent.width;
        const float scaleY =
            static_cast<float>(outputExtent.height) / renderExtent.height;
        const float scale = scaleX > scaleY ? scaleX : scaleY;
        return static_cast<std::uint32_t>(32.0f * scale * scale + 0.5f);
    }

    void XessUpscaler::Execute(const vk::CommandBuffer   commandBuffer,
                               const UpscaleFrameInputs& inputs)
    {
        const auto* api = XessRuntime::Entries();
        if (!mContext || !api || !inputs.sceneColor || !inputs.depth ||
            !inputs.velocity)
            return;
        if (inputs.frameIndex >= mOutputs.size() ||
            !mOutputs[inputs.frameIndex])
            return;

        const auto& output = mOutputs[inputs.frameIndex];

        // Output is written as a storage image; its old content is unused.
        {
            vk::ImageMemoryBarrier toGeneral {};
            toGeneral.setOldLayout(vk::ImageLayout::eUndefined)
                .setNewLayout(vk::ImageLayout::eGeneral)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setImage(output->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eComputeShader, {}, {}, {},
                toGeneral);
        }

        // XeSS reads depth in shader-read layout; the renderer leaves it in
        // depth-stencil read-only (see the restore below).
        {
            vk::ImageMemoryBarrier toShaderRead {};
            toShaderRead
                .setOldLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(
                    vk::AccessFlagBits::eDepthStencilAttachmentRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(inputs.depth->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    DepthAspectMask(inputs.depth->GetFormat()), 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eAllCommands, {}, {}, {},
                toShaderRead);
        }

        xess_vk_execute_params_t params {};
        params.colorTexture = ViewInfo(
            inputs.sceneColor, VK_IMAGE_ASPECT_COLOR_BIT, inputs.renderExtent);
        params.velocityTexture =
            ViewInfo(inputs.velocity,
                     VK_IMAGE_ASPECT_COLOR_BIT,
                     inputs.renderExtent);
        params.depthTexture = ViewInfo(
            inputs.depth, VK_IMAGE_ASPECT_DEPTH_BIT, inputs.renderExtent);
        params.outputTexture =
            ViewInfo(output, VK_IMAGE_ASPECT_COLOR_BIT, inputs.outputExtent);
        params.exposureScaleTexture.image           = nullptr;
        params.exposureScaleTexture.imageView       = nullptr;
        // 1.0 where the pixel has no valid motion vector (translucents,
        // billboards): XeSS then ignores its history there.
        if (inputs.reactiveMask)
            params.responsivePixelMaskTexture = ViewInfo(
                inputs.reactiveMask, VK_IMAGE_ASPECT_COLOR_BIT,
                inputs.renderExtent);
        else
        {
            params.responsivePixelMaskTexture.image     = nullptr;
            params.responsivePixelMaskTexture.imageView = nullptr;
        }

        // The projection shifts the image by +jitterPixels (x right, y down),
        // and XeSS takes the same shift on both axes. Checked on screen: with
        // the Y sign negated (as the Intel VK sample passes it) the image
        // shook, with +jitterPixels.y it is stable.
        params.jitterOffsetX = inputs.jitterPixels.x;
        params.jitterOffsetY = inputs.jitterPixels.y;
        params.exposureScale = 1.0f;
        params.resetHistory  = mResetHistory || inputs.resetHistory ? 1u : 0u;
        params.inputWidth    = inputs.renderExtent.width;
        params.inputHeight   = inputs.renderExtent.height;

        const auto ret =
            api->execute(mContext,
                         static_cast<VkCommandBuffer>(commandBuffer),
                         &params);
        mResetHistory = ret != XESS_RESULT_SUCCESS;

        // Hand the output to the sampling passes (composite, bloom).
        {
            vk::ImageMemoryBarrier toSampled {};
            toSampled.setOldLayout(vk::ImageLayout::eGeneral)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(output->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eComputeShader,
                vk::PipelineStageFlagBits::eFragmentShader |
                    vk::PipelineStageFlagBits::eComputeShader,
                {}, {}, {}, toSampled);
        }

        // Later passes (translucent WBOIT) expect depth-stencil read-only.
        {
            vk::ImageMemoryBarrier restoreDepth {};
            restoreDepth.setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(
                    vk::AccessFlagBits::eShaderRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead)
                .setImage(inputs.depth->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    DepthAspectMask(inputs.depth->GetFormat()), 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eAllCommands, {}, {}, {},
                restoreDepth);
        }
    }

    skr::Arc<Image> XessUpscaler::GetOutputImage(
        const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mOutputs.size())
            return {};
        return mOutputs[frameIndex];
    }

} // namespace FREYA_NAMESPACE

#endif
