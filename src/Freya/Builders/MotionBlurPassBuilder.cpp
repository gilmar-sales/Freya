#include "Freya/Builders/MotionBlurPassBuilder.hpp"

#include "Freya/Internal/RenderFormats.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

#include <array>
#include <vector>

namespace FREYA_NAMESPACE
{
    MotionBlurPassBuilder::MotionBlurPassBuilder(
        const skr::Arc<Device>&               device,
        const skr::Arc<FreyaOptions>&         freyaOptions,
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mDevice(device), mFreyaOptions(freyaOptions),
        mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<MotionBlurPass> MotionBlurPassBuilder::Build(
        const vk::Extent2D   extent,
        const std::uint32_t frameCount)
    {
        auto& vkDevice = mDevice->Get();

        // Render pass: one colour attachment that is loaded as don't-care
        // (the blur overwrites every pixel) and left in the layout the
        // deferred pass produced.
        const auto attachment =
            vk::AttachmentDescription()
                .setFormat(RenderFormats::GBufferSceneColor)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eColorAttachmentOptimal)
                .setFinalLayout(vk::ImageLayout::eColorAttachmentOptimal);
        const auto colorRef =
            vk::AttachmentReference()
                .setAttachment(0)
                .setLayout(vk::ImageLayout::eColorAttachmentOptimal);
        const auto subpass = vk::SubpassDescription()
                                 .setPipelineBindPoint(
                                     vk::PipelineBindPoint::eGraphics)
                                 .setColorAttachmentCount(1)
                                 .setPColorAttachments(&colorRef);
        const auto dependency =
            vk::SubpassDependency()
                .setSrcSubpass(VK_SUBPASS_EXTERNAL)
                .setDstSubpass(0)
                .setSrcStageMask(vk::PipelineStageFlagBits::eTransfer |
                                 vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite |
                                  vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setDstAccessMask(vk::AccessFlagBits::eColorAttachmentWrite |
                                  vk::AccessFlagBits::eColorAttachmentRead);
        const auto renderPass = vkDevice.createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachment)
                .setSubpasses(subpass)
                .setDependencies(dependency));

        // Two combined samplers: binding 0 = copy of the scene (linear),
        // binding 1 = velocity (nearest, it is a per-pixel vector).
        const std::array bindings = {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment),
        };
        const auto setLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        const auto poolSize = vk::DescriptorPoolSize()
                                  .setType(
                                      vk::DescriptorType::eCombinedImageSampler)
                                  .setDescriptorCount(2 * frameCount);
        const auto descriptorPool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizes(poolSize)
                .setMaxSets(frameCount));

        const std::vector<vk::DescriptorSetLayout> layouts(frameCount,
                                                           setLayout);
        auto sets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(descriptorPool)
                .setSetLayouts(layouts));

        const auto clampSampler = [&](vk::Filter filter) {
            return vkDevice.createSampler(
                vk::SamplerCreateInfo()
                    .setMagFilter(filter)
                    .setMinFilter(filter)
                    .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                    .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                    .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                    .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));
        };
        const auto linearSampler  = clampSampler(vk::Filter::eLinear);
        const auto nearestSampler = clampSampler(vk::Filter::eNearest);

        // Scratch copies of the scene, one per frame slot. They use the scene
        // colour usage, which already allows transfer and sampling.
        std::vector<skr::Arc<Image>> copyImages(frameCount);
        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            copyImages[i] =
                mServiceProvider->GetService<ImageBuilder>()
                    ->SetUsage(ImageUsage::GBufferSceneColor)
                    .SetWidth(extent.width)
                    .SetHeight(extent.height)
                    .SetSamples(vk::SampleCountFlagBits::e1)
                    .Build();

            const auto copyInfo =
                vk::DescriptorImageInfo()
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setImageView(copyImages[i]->GetImageView())
                    .setSampler(linearSampler);
            vkDevice.updateDescriptorSets(
                vk::WriteDescriptorSet()
                    .setDstSet(sets[i])
                    .setDstBinding(0)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(copyInfo),
                nullptr);
        }

        const auto pushRange =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eFragment)
                .setOffset(0)
                .setSize(sizeof(MotionBlurPass::PushConstants));
        const auto pipelineLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(setLayout)
                .setPushConstantRanges(pushRange));

        // Shaders are compiled from Shaders/ at build time into shaderRoot.
        const auto& root       = mFreyaOptions->shaderRoot;
        auto        loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };
        auto vertShader = loadShader("DeferredCompressed/composing.vert.spv");
        auto fragShader = loadShader("Post/motion_blur.frag.spv");

        const std::array stages = {
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eVertex)
                .setModule(vertShader->Get())
                .setPName("main"),
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eFragment)
                .setModule(fragShader->Get())
                .setPName("main"),
        };

        const vk::PipelineVertexInputStateCreateInfo emptyVertexInput {};
        const auto inputAssembly =
            vk::PipelineInputAssemblyStateCreateInfo()
                .setTopology(vk::PrimitiveTopology::eTriangleList);
        const auto viewportState = vk::PipelineViewportStateCreateInfo()
                                       .setViewportCount(1)
                                       .setScissorCount(1);
        const auto rasterizer =
            vk::PipelineRasterizationStateCreateInfo()
                .setPolygonMode(vk::PolygonMode::eFill)
                .setCullMode(vk::CullModeFlagBits::eNone)
                .setFrontFace(vk::FrontFace::eCounterClockwise)
                .setLineWidth(1.0f);
        const auto multisampling =
            vk::PipelineMultisampleStateCreateInfo()
                .setRasterizationSamples(vk::SampleCountFlagBits::e1);
        const auto noDepthStencil =
            vk::PipelineDepthStencilStateCreateInfo()
                .setDepthTestEnable(false)
                .setDepthWriteEnable(false);
        const auto noBlend =
            vk::PipelineColorBlendAttachmentState()
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA)
                .setBlendEnable(false);
        const auto blendState = vk::PipelineColorBlendStateCreateInfo()
                                    .setAttachmentCount(1)
                                    .setPAttachments(&noBlend);
        const std::array dynamicStates = { vk::DynamicState::eViewport,
                                           vk::DynamicState::eScissor };
        const auto dynamicState = vk::PipelineDynamicStateCreateInfo()
                                      .setDynamicStates(dynamicStates);

        const auto pipeline =
            vkDevice
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(),
                    vk::GraphicsPipelineCreateInfo()
                        .setStages(stages)
                        .setPVertexInputState(&emptyVertexInput)
                        .setPInputAssemblyState(&inputAssembly)
                        .setPViewportState(&viewportState)
                        .setPRasterizationState(&rasterizer)
                        .setPDepthStencilState(&noDepthStencil)
                        .setPMultisampleState(&multisampling)
                        .setPColorBlendState(&blendState)
                        .setPDynamicState(&dynamicState)
                        .setLayout(pipelineLayout)
                        .setRenderPass(renderPass)
                        .setSubpass(0))
                .value;

        vkDevice.destroyShaderModule(vertShader->Get());
        vkDevice.destroyShaderModule(fragShader->Get());

        return skr::MakeArc<MotionBlurPass>(
            mDevice, extent, renderPass, pipelineLayout, pipeline, setLayout,
            descriptorPool, std::move(sets), std::move(copyImages),
            linearSampler, nearestSampler);
    }
} // namespace FREYA_NAMESPACE
