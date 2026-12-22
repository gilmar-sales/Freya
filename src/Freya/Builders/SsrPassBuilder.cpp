#include "Freya/Builders/SsrPassBuilder.hpp"

#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"
#include "Freya/Internal/RenderFormats.hpp"

#include <array>

namespace FREYA_NAMESPACE
{
    SsrPassBuilder::SsrPassBuilder(
        const skr::Arc<Device>&               device,
        const skr::Arc<WindowOptions>&        freyaOptions,
        const skr::Arc<EngineOptions>&        engineOptions,
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mDevice(device), mWindowOptions(freyaOptions),
        mEngineOptions(engineOptions), mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<SsrPass> SsrPassBuilder::Build(
        const vk::DescriptorSetLayout       lightingSetLayout,
        const std::vector<skr::Arc<Image>>& sceneImages,
        const vk::Extent2D                  renderExtent)
    {
        const auto  frameCount = mWindowOptions->frameCount;
        auto&       vkDevice   = mDevice->Get();
        const auto& root       = mEngineOptions->shaderRoot;

        auto loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };

        auto traceShader = loadShader("DeferredCompressed/ssr.comp.spv");
        auto applyVert   = loadShader("DeferredCompressed/ssr_apply.vert.spv");
        auto applyFrag   = loadShader("DeferredCompressed/ssr_apply.frag.spv");

        const auto traceSize =
            SsrTraceExtent(renderExtent.width, renderExtent.height,
                           mWindowOptions->ssr.halfRes);
        const vk::Extent2D traceExtent { traceSize.width, traceSize.height };

        // Trace output: RGBA16F storage, written by the trace and sampled by
        // the apply.
        auto imageBuilder = mServiceProvider->GetService<ImageBuilder>();
        std::vector<skr::Arc<Image>> traceImages;
        traceImages.reserve(frameCount);
        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            traceImages.push_back(imageBuilder->SetUsage(ImageUsage::Ssr)
                                      .SetWidth(traceExtent.width)
                                      .SetHeight(traceExtent.height)
                                      .SetSamples(vk::SampleCountFlagBits::e1)
                                      .Build());
        }

        // Linear filtering: the trace may be half resolution, and the apply
        // upsamples it. Clamp keeps the screen border defined.
        auto sampler = vkDevice.createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

        // Set 1 of the trace: output storage image, scene colour.
        auto traceBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eCompute),
        };
        auto traceSetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(traceBindings));

        // Set 0 of the apply: the trace output.
        auto applyBindings = std::array {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment),
        };
        auto applySetLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(applyBindings));

        auto poolSizes = std::array {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(frameCount * 2),
        };
        auto descriptorPool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                frameCount * 2));

        std::vector<vk::DescriptorSetLayout> traceLayouts(frameCount,
                                                          traceSetLayout);
        std::vector<vk::DescriptorSetLayout> applyLayouts(frameCount,
                                                          applySetLayout);
        auto traceSets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(descriptorPool)
                .setSetLayouts(traceLayouts));
        auto applySets = vkDevice.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(descriptorPool)
                .setSetLayouts(applyLayouts));

        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            const auto traceView = traceImages[i]->GetImageView();
            const auto sceneView = sceneImages[i]->GetImageView();

            auto storageInfo = vk::DescriptorImageInfo()
                                   .setImageView(traceView)
                                   .setImageLayout(vk::ImageLayout::eGeneral);
            auto sceneInfo =
                vk::DescriptorImageInfo()
                    .setSampler(sampler)
                    .setImageView(sceneView)
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
            auto traceOutInfo =
                vk::DescriptorImageInfo()
                    .setSampler(sampler)
                    .setImageView(traceView)
                    .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);

            auto writes = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(traceSets[i])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setImageInfo(storageInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(traceSets[i])
                    .setDstBinding(1)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(sceneInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(applySets[i])
                    .setDstBinding(0)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(traceOutInfo),
            };
            vkDevice.updateDescriptorSets(writes, {});
        }

        // Trace: lighting set + own set, push constants for the settings.
        const auto traceSetLayouts =
            std::array { lightingSetLayout, traceSetLayout };
        auto tracePush =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eCompute)
                .setOffset(0)
                .setSize(static_cast<std::uint32_t>(sizeof(SsrPushConstants)));
        auto traceLayout = vkDevice.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(traceSetLayouts)
                .setPushConstantRanges(tracePush));

        auto traceStage =
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eCompute)
                .setModule(traceShader->Get())
                .setPName("main");
        auto tracePipeline =
            vkDevice
                .createComputePipeline(mDevice->GetPipelineCache(),
                                       vk::ComputePipelineCreateInfo()
                                           .setStage(traceStage)
                                           .setLayout(traceLayout))
                .value;
        vkDevice.destroyShaderModule(traceShader->Get());

        // Apply: additive fullscreen blend into the scene colour (LOAD).
        // The lit scene is the lighting pass's colour target (B10G11R11), not
        // the HDR format used by the translucent resolve.
        auto sceneAttachment =
            vk::AttachmentDescription()
                .setFormat(RenderFormats::GBufferSceneColor)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eColorAttachmentOptimal)
                .setFinalLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        auto colorRef = vk::AttachmentReference().setAttachment(0).setLayout(
            vk::ImageLayout::eColorAttachmentOptimal);
        auto applySubpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(colorRef);
        auto applyDeps = std::array {
            vk::SubpassDependency()
                .setSrcSubpass(VK_SUBPASS_EXTERNAL)
                .setDstSubpass(0)
                .setSrcStageMask(vk::PipelineStageFlagBits::eFragmentShader |
                                 vk::PipelineStageFlagBits::eComputeShader)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eColorAttachmentWrite |
                                  vk::AccessFlagBits::eColorAttachmentRead),
            vk::SubpassDependency()
                .setSrcSubpass(0)
                .setDstSubpass(VK_SUBPASS_EXTERNAL)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setDstStageMask(vk::PipelineStageFlagBits::eFragmentShader |
                                 vk::PipelineStageFlagBits::eComputeShader)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead),
        };
        auto applyRenderPass = vkDevice.createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(sceneAttachment)
                .setSubpasses(applySubpass)
                .setDependencies(applyDeps));

        auto applyLayoutInfo =
            vk::PipelineLayoutCreateInfo().setSetLayouts(applySetLayout);
        auto applyLayout = vkDevice.createPipelineLayout(applyLayoutInfo);

        auto applyStages = std::array {
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eVertex)
                .setModule(applyVert->Get())
                .setPName("main"),
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eFragment)
                .setModule(applyFrag->Get())
                .setPName("main"),
        };
        auto emptyVertexInput = vk::PipelineVertexInputStateCreateInfo();
        auto inputAssembly =
            vk::PipelineInputAssemblyStateCreateInfo().setTopology(
                vk::PrimitiveTopology::eTriangleList);
        auto viewportState = vk::PipelineViewportStateCreateInfo()
                                 .setViewportCount(1)
                                 .setScissorCount(1);
        auto rasterizer =
            vk::PipelineRasterizationStateCreateInfo()
                .setPolygonMode(vk::PolygonMode::eFill)
                .setCullMode(vk::CullModeFlagBits::eNone)
                .setFrontFace(vk::FrontFace::eCounterClockwise)
                .setLineWidth(1.0f);
        auto multisample =
            vk::PipelineMultisampleStateCreateInfo().setRasterizationSamples(
                vk::SampleCountFlagBits::e1);
        auto noDepth = vk::PipelineDepthStencilStateCreateInfo()
                           .setDepthTestEnable(false)
                           .setDepthWriteEnable(false);
        // ONE + ONE: the delta adds to the lit scene.
        auto additive =
            vk::PipelineColorBlendAttachmentState()
                .setBlendEnable(true)
                .setSrcColorBlendFactor(vk::BlendFactor::eOne)
                .setDstColorBlendFactor(vk::BlendFactor::eOne)
                .setColorBlendOp(vk::BlendOp::eAdd)
                .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
                .setDstAlphaBlendFactor(vk::BlendFactor::eOne)
                .setAlphaBlendOp(vk::BlendOp::eAdd)
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA);
        auto blendState =
            vk::PipelineColorBlendStateCreateInfo().setAttachments(additive);
        auto dynamicStates = std::array {
            vk::DynamicState::eViewport,
            vk::DynamicState::eScissor,
        };
        auto dynamicState =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(
                dynamicStates);

        auto applyPipeline =
            vkDevice
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(),
                    vk::GraphicsPipelineCreateInfo()
                        .setStages(applyStages)
                        .setPVertexInputState(&emptyVertexInput)
                        .setPInputAssemblyState(&inputAssembly)
                        .setPViewportState(&viewportState)
                        .setPRasterizationState(&rasterizer)
                        .setPMultisampleState(&multisample)
                        .setPDepthStencilState(&noDepth)
                        .setPColorBlendState(&blendState)
                        .setPDynamicState(&dynamicState)
                        .setLayout(applyLayout)
                        .setRenderPass(applyRenderPass)
                        .setSubpass(0))
                .value;
        // Raw view: the same shader with blending off, so the reflection term
        // replaces the scene (DeferredCompressed debug view SsrRaw).
        auto replace =
            vk::PipelineColorBlendAttachmentState()
                .setBlendEnable(false)
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA);
        auto replaceState =
            vk::PipelineColorBlendStateCreateInfo().setAttachments(replace);
        auto applyRawPipeline =
            vkDevice
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(),
                    vk::GraphicsPipelineCreateInfo()
                        .setStages(applyStages)
                        .setPVertexInputState(&emptyVertexInput)
                        .setPInputAssemblyState(&inputAssembly)
                        .setPViewportState(&viewportState)
                        .setPRasterizationState(&rasterizer)
                        .setPMultisampleState(&multisample)
                        .setPDepthStencilState(&noDepth)
                        .setPColorBlendState(&replaceState)
                        .setPDynamicState(&dynamicState)
                        .setLayout(applyLayout)
                        .setRenderPass(applyRenderPass)
                        .setSubpass(0))
                .value;
        vkDevice.destroyShaderModule(applyVert->Get());
        vkDevice.destroyShaderModule(applyFrag->Get());

        std::vector<vk::Framebuffer> framebuffers(frameCount);
        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            const auto attachment = sceneImages[i]->GetImageView();
            framebuffers[i]       = vkDevice.createFramebuffer(
                vk::FramebufferCreateInfo()
                    .setRenderPass(applyRenderPass)
                    .setAttachments(attachment)
                    .setWidth(renderExtent.width)
                    .setHeight(renderExtent.height)
                    .setLayers(1));
        }

        SsrResources resources;
        resources.traceCompute      = tracePipeline;
        resources.traceLayout       = traceLayout;
        resources.applyPipeline     = applyPipeline;
        resources.applyRawPipeline  = applyRawPipeline;
        resources.applyLayout       = applyLayout;
        resources.applyRenderPass   = applyRenderPass;
        resources.traceSetLayout    = traceSetLayout;
        resources.applySetLayout    = applySetLayout;
        resources.descriptorPool    = descriptorPool;
        resources.traceSets         = std::move(traceSets);
        resources.applySets         = std::move(applySets);
        resources.sampler           = sampler;
        resources.sceneImages       = sceneImages;
        resources.traceImages       = std::move(traceImages);
        resources.applyFramebuffers = std::move(framebuffers);

        return skr::MakeArc<SsrPass>(
            mDevice, std::move(resources), renderExtent, traceExtent);
    }
} // namespace FREYA_NAMESPACE
