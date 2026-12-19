#include "Freya/Builders/BloomPassBuilder.hpp"

#include "Freya/Core/Passes/BloomPyramid.hpp"
#include "Freya/Internal/VulkanCompat.hpp"

#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"

namespace FREYA_NAMESPACE
{
    BloomPassBuilder::BloomPassBuilder(
        const skr::Arc<Device>&               device,
        const skr::Arc<WindowOptions>&        freyaOptions,
        const skr::Arc<EngineOptions>&        engineOptions,
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mDevice(device), mWindowOptions(freyaOptions),
        mEngineOptions(engineOptions), mServiceProvider(serviceProvider)
    {
    }

    skr::Arc<BloomPass> BloomPassBuilder::Build(vk::Extent2D fullExtent)
    {
        auto pass        = skr::MakeArc<BloomPass>(mDevice, mWindowOptions);
        pass->mWritePass = createRenderPass(false);
        pass->mBlendPass = createRenderPass(true);

        const auto& root       = mEngineOptions->shaderRoot;
        auto        loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };

        auto vertShader = loadShader("DeferredCompressed/composing.vert.spv");
        auto threshFrag = loadShader("DeferredCompressed/threshold.frag.spv");
        auto downFrag   = loadShader("DeferredCompressed/downsample.frag.spv");
        auto upFrag     = loadShader("DeferredCompressed/upsample.frag.spv");

        auto makeStage = [](vk::ShaderModule        module,
                            vk::ShaderStageFlagBits stage) {
            return vk::PipelineShaderStageCreateInfo()
                .setStage(stage)
                .setModule(module)
                .setPName("main");
        };

        auto vertStage =
            makeStage(vertShader->Get(), vk::ShaderStageFlagBits::eVertex);
        auto threshStages = {
            vertStage,
            makeStage(threshFrag->Get(), vk::ShaderStageFlagBits::eFragment)
        };
        auto downStages = {
            vertStage,
            makeStage(downFrag->Get(), vk::ShaderStageFlagBits::eFragment)
        };
        auto upStages = { vertStage,
                          makeStage(upFrag->Get(),
                                    vk::ShaderStageFlagBits::eFragment) };

        const auto sizes = BloomPyramidExtents(
            { fullExtent.width, fullExtent.height }, *mWindowOptions);
        const auto frameCount = mWindowOptions->frameCount;
        const auto setCount =
            frameCount * (1u + static_cast<std::uint32_t>(sizes.size()));

        auto samplerBinding =
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment)
                .setPImmutableSamplers(nullptr);

        auto layoutInfo =
            vk::DescriptorSetLayoutCreateInfo().setBindings(samplerBinding);
        pass->mDescriptorSetLayout =
            mDevice->Get().createDescriptorSetLayout(layoutInfo);

        auto poolSize = vk::DescriptorPoolSize()
                            .setType(vk::DescriptorType::eCombinedImageSampler)
                            .setDescriptorCount(setCount);

        auto poolInfo = vk::DescriptorPoolCreateInfo()
                            .setPoolSizeCount(1)
                            .setPPoolSizes(&poolSize)
                            .setMaxSets(setCount);

        pass->mDescriptorPool = mDevice->Get().createDescriptorPool(poolInfo);

        const std::vector layouts(setCount, pass->mDescriptorSetLayout);
        auto allocInfo = vk::DescriptorSetAllocateInfo()
                             .setDescriptorPool(pass->mDescriptorPool)
                             .setSetLayouts(layouts);

        auto allSets = mDevice->Get().allocateDescriptorSets(allocInfo);

        pass->mSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setMipmapMode(vk::SamplerMipmapMode::eLinear)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

        auto nextSet = allSets.begin();
        pass->mFrames.resize(frameCount);
        for (auto& frame : pass->mFrames)
        {
            frame.scene = *nextSet++;
            frame.levels.reserve(sizes.size());
            for (const auto size : sizes)
            {
                auto& level  = frame.levels.emplace_back();
                level.extent = ToVkExtent(size);
                level.image =
                    mServiceProvider->GetService<ImageBuilder>()
                        ->SetUsage(ImageUsage::Color)
                        .SetFormat(vk::Format::eR16G16B16A16Sfloat)
                        .SetWidth(size.width)
                        .SetHeight(size.height)
                        .SetSamples(vk::SampleCountFlagBits::e1)
                        .Build();
                level.sampled   = *nextSet++;
                const auto view = level.image->GetImageView();
                pass->BindImage(level.sampled, view);
                level.framebuffer = mDevice->Get().createFramebuffer(
                    vk::FramebufferCreateInfo()
                        .setRenderPass(pass->mWritePass)
                        .setAttachments(view)
                        .setWidth(size.width)
                        .setHeight(size.height)
                        .setLayers(1));
            }
        }

        auto pushRange = vk::PushConstantRange()
                             .setStageFlags(vk::ShaderStageFlagBits::eFragment)
                             .setOffset(0)
                             .setSize(sizeof(BloomPass::Push));

        auto pipelineLayoutInfo =
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(pass->mDescriptorSetLayout)
                .setPushConstantRanges(pushRange);
        pass->mPipelineLayout =
            mDevice->Get().createPipelineLayout(pipelineLayoutInfo);

        auto inputAssembly =
            vk::PipelineInputAssemblyStateCreateInfo()
                .setTopology(vk::PrimitiveTopology::eTriangleList)
                .setPrimitiveRestartEnable(false);

        auto viewportState = vk::PipelineViewportStateCreateInfo()
                                 .setViewportCount(1)
                                 .setScissorCount(1);

        auto rasterizer =
            vk::PipelineRasterizationStateCreateInfo()
                .setDepthClampEnable(false)
                .setRasterizerDiscardEnable(false)
                .setPolygonMode(vk::PolygonMode::eFill)
                .setCullMode(vk::CullModeFlagBits::eNone)
                .setFrontFace(vk::FrontFace::eCounterClockwise)
                .setLineWidth(1.0f)
                .setDepthBiasEnable(false);

        auto dynamicStates = std::vector { vk::DynamicState::eViewport,
                                           vk::DynamicState::eScissor };
        auto dynamicState =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(
                dynamicStates);

        auto multisampling =
            vk::PipelineMultisampleStateCreateInfo()
                .setSampleShadingEnable(false)
                .setRasterizationSamples(vk::SampleCountFlagBits::e1);

        auto attachment =
            vk::PipelineColorBlendAttachmentState()
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA)
                .setBlendEnable(false);

        auto noDepthStencil =
            vk::PipelineDepthStencilStateCreateInfo()
                .setDepthTestEnable(false)
                .setDepthWriteEnable(false)
                .setDepthBoundsTestEnable(false)
                .setStencilTestEnable(false);

        auto emptyVertexInput = vk::PipelineVertexInputStateCreateInfo()
                                    .setVertexBindingDescriptions({})
                                    .setVertexAttributeDescriptions({});

        auto makePipeline = [&](const auto& stages, vk::RenderPass renderPass) {
            auto blendState =
                vk::PipelineColorBlendStateCreateInfo()
                    .setLogicOpEnable(false)
                    .setLogicOp(vk::LogicOp::eCopy)
                    .setBlendConstants({ 0.0f, 0.0f, 0.0f, 0.0f })
                    .setAttachmentCount(1)
                    .setPAttachments(&attachment);

            return mDevice->Get()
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
                        .setLayout(pass->mPipelineLayout)
                        .setRenderPass(renderPass)
                        .setSubpass(0)
                        .setBasePipelineHandle(nullptr))
                .value;
        };

        pass->mThreshold  = makePipeline(threshStages, pass->mWritePass);
        pass->mDownsample = makePipeline(downStages, pass->mWritePass);

        // Weighted additive reconstruction. The coefficients sum to one
        // so adding more levels does not amplify constant radiance.
        attachment.setBlendEnable(true)
            .setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
            .setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
            .setColorBlendOp(vk::BlendOp::eAdd)
            .setSrcAlphaBlendFactor(vk::BlendFactor::eZero)
            .setDstAlphaBlendFactor(vk::BlendFactor::eOne)
            .setAlphaBlendOp(vk::BlendOp::eAdd);
        pass->mUpsample = makePipeline(upStages, pass->mBlendPass);

        mDevice->Get().destroyShaderModule(vertShader->Get());
        mDevice->Get().destroyShaderModule(threshFrag->Get());
        mDevice->Get().destroyShaderModule(downFrag->Get());
        mDevice->Get().destroyShaderModule(upFrag->Get());

        return pass;
    }

    vk::RenderPass BloomPassBuilder::createRenderPass(bool load) const
    {
        // Compatible passes share framebuffers. Only the upward sweep needs
        // the previous contents of its target.
        constexpr auto readable = vk::ImageLayout::eShaderReadOnlyOptimal;
        const auto     attachment =
            vk::AttachmentDescription()
                .setFormat(vk::Format::eR16G16B16A16Sfloat)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(load ? vk::AttachmentLoadOp::eLoad
                                : vk::AttachmentLoadOp::eDontCare)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(load ? readable : vk::ImageLayout::eUndefined)
                .setFinalLayout(readable);
        const vk::AttachmentReference color(
            0, vk::ImageLayout::eColorAttachmentOptimal);
        const auto subpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(color);

        // Texture filters cross pixel boundaries. Synchronize the entire
        // image, including reads before reusing a finer level for blending.
        constexpr auto output =
            vk::PipelineStageFlagBits::eColorAttachmentOutput;
        constexpr auto   fragment = vk::PipelineStageFlagBits::eFragmentShader;
        constexpr auto   write    = vk::AccessFlagBits::eColorAttachmentWrite;
        constexpr auto   sample   = vk::AccessFlagBits::eShaderRead;
        const std::array dependencies {
            vk::SubpassDependency(
                vk::SubpassExternal, 0, fragment | output, output,
                sample | write,
                vk::AccessFlagBits::eColorAttachmentRead | write),
            vk::SubpassDependency(0, vk::SubpassExternal, output, fragment,
                                  write, sample)
        };
        return mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachment)
                .setSubpasses(subpass)
                .setDependencies(dependencies));
    }
} // namespace FREYA_NAMESPACE
