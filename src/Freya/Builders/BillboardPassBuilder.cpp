#include "Freya/Builders/BillboardPassBuilder.hpp"

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Billboard/BillboardGpu.hpp"
#include "Freya/Core/BillboardDraw.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"
#include "Freya/Internal/RenderFormats.hpp"

#include "Freya/Math/Math.hpp"
#include <array>
namespace FREYA_NAMESPACE
{
    namespace
    {
        struct BillboardPush
        {
            Mat4 view { 1.f };
            Mat4 proj { 1.f };
        };
    } // namespace

    BillboardPassBuilder::BillboardPassBuilder(
        const skr::Arc<Device>&                      device,
        const skr::Arc<PhysicalDevice>&              physicalDevice,
        const skr::Arc<Surface>&                     surface,
        const skr::Arc<WindowOptions>&               freyaOptions,
        const skr::Arc<EngineOptions>&               engineOptions,
        const skr::Arc<MaterialDescriptorResources>& materials,
        const skr::Arc<skr::ServiceProvider>&        serviceProvider) :
        mDevice(device), mPhysicalDevice(physicalDevice), mSurface(surface),
        mWindowOptions(freyaOptions), mEngineOptions(engineOptions),
        mMaterials(materials), mServiceProvider(serviceProvider)
    {
    }

    vk::RenderPass BillboardPassBuilder::createHdrRenderPass(
        const vk::Format depthFormat) const
    {
        auto attachments = std::array {
            vk::AttachmentDescription()
                .setFormat(RenderFormats::HdrScene)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setFinalLayout(vk::ImageLayout::eShaderReadOnlyOptimal),
            vk::AttachmentDescription()
                .setFormat(depthFormat)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setFinalLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal),
            // Reactive mask (translucent coverage): kept in shader-read
            // layout outside this pass, written as a color attachment inside.
            vk::AttachmentDescription()
                .setFormat(RenderFormats::ReactiveMask)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setFinalLayout(vk::ImageLayout::eShaderReadOnlyOptimal),
        };

        auto colorRefs = std::array {
            vk::AttachmentReference().setAttachment(0).setLayout(
                vk::ImageLayout::eColorAttachmentOptimal),
            vk::AttachmentReference().setAttachment(2).setLayout(
                vk::ImageLayout::eColorAttachmentOptimal),
        };
        auto depthRef = vk::AttachmentReference().setAttachment(1).setLayout(
            vk::ImageLayout::eDepthStencilReadOnlyOptimal);
        auto depthInputRef =
            vk::AttachmentReference().setAttachment(1).setLayout(
                vk::ImageLayout::eDepthStencilReadOnlyOptimal);

        auto subpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(colorRefs)
                .setPDepthStencilAttachment(&depthRef)
                .setInputAttachments(depthInputRef);

        auto deps = std::array {
            vk::SubpassDependency()
                .setSrcSubpass(VK_SUBPASS_EXTERNAL)
                .setDstSubpass(0)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests |
                    vk::PipelineStageFlagBits::eFragmentShader)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests |
                    vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(
                    vk::AccessFlagBits::eShaderRead |
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead)
                .setDstAccessMask(
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eColorAttachmentRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead |
                    vk::AccessFlagBits::eInputAttachmentRead),
            vk::SubpassDependency()
                .setSrcSubpass(0)
                .setDstSubpass(VK_SUBPASS_EXTERNAL)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setDstStageMask(vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead),
        };

        return mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachments)
                .setSubpasses(subpass)
                .setDependencies(deps));
    }

    vk::RenderPass BillboardPassBuilder::createLdrRenderPass(
        const vk::Format depthFormat) const
    {
        const auto surfaceFormat = mSurface->QuerySurfaceFormat().format;
        auto       attachments   = std::array {
            vk::AttachmentDescription()
                .setFormat(surfaceFormat)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::ePresentSrcKHR)
                .setFinalLayout(vk::ImageLayout::ePresentSrcKHR),
            vk::AttachmentDescription()
                .setFormat(depthFormat)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setFinalLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal),
        };

        auto colorRef = vk::AttachmentReference().setAttachment(0).setLayout(
            vk::ImageLayout::eColorAttachmentOptimal);
        auto depthRef = vk::AttachmentReference().setAttachment(1).setLayout(
            vk::ImageLayout::eDepthStencilReadOnlyOptimal);
        auto depthInputRef =
            vk::AttachmentReference().setAttachment(1).setLayout(
                vk::ImageLayout::eDepthStencilReadOnlyOptimal);

        auto subpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(colorRef)
                .setPDepthStencilAttachment(&depthRef)
                .setInputAttachments(depthInputRef);

        auto deps = std::array {
            vk::SubpassDependency()
                .setSrcSubpass(VK_SUBPASS_EXTERNAL)
                .setDstSubpass(0)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests |
                    vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead)
                .setDstAccessMask(
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eColorAttachmentRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead |
                    vk::AccessFlagBits::eInputAttachmentRead),
            vk::SubpassDependency()
                .setSrcSubpass(0)
                .setDstSubpass(VK_SUBPASS_EXTERNAL)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setDstStageMask(vk::PipelineStageFlagBits::eBottomOfPipe)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eNone),
        };

        return mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachments)
                .setSubpasses(subpass)
                .setDependencies(deps));
    }

    vk::RenderPass BillboardPassBuilder::createOffscreenLdrRenderPass(
        const vk::Format depthFormat) const
    {
        // Post-tonemap UI into a sampled viewport (ShaderReadOnly ↔ load).
        const auto surfaceFormat = mSurface->QuerySurfaceFormat().format;
        auto       attachments   = std::array {
            vk::AttachmentDescription()
                .setFormat(surfaceFormat)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setFinalLayout(vk::ImageLayout::eShaderReadOnlyOptimal),
            vk::AttachmentDescription()
                .setFormat(depthFormat)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setFinalLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal),
        };

        auto colorRef = vk::AttachmentReference().setAttachment(0).setLayout(
            vk::ImageLayout::eColorAttachmentOptimal);
        auto depthRef = vk::AttachmentReference().setAttachment(1).setLayout(
            vk::ImageLayout::eDepthStencilReadOnlyOptimal);
        auto depthInputRef =
            vk::AttachmentReference().setAttachment(1).setLayout(
                vk::ImageLayout::eDepthStencilReadOnlyOptimal);

        auto subpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(colorRef)
                .setPDepthStencilAttachment(&depthRef)
                .setInputAttachments(depthInputRef);

        auto deps = std::array {
            vk::SubpassDependency()
                .setSrcSubpass(VK_SUBPASS_EXTERNAL)
                .setDstSubpass(0)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eFragmentShader |
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests |
                    vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eShaderRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead)
                .setDstAccessMask(
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eColorAttachmentRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead |
                    vk::AccessFlagBits::eInputAttachmentRead),
            vk::SubpassDependency()
                .setSrcSubpass(0)
                .setDstSubpass(VK_SUBPASS_EXTERNAL)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setDstStageMask(vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead),
        };

        return mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachments)
                .setSubpasses(subpass)
                .setDependencies(deps));
    }

    vk::Pipeline BillboardPassBuilder::createPipeline(
        const vk::ShaderModule vert, const vk::ShaderModule frag,
        const vk::PipelineLayout layout, const vk::RenderPass renderPass,
        const bool additive, const bool depthTest, const bool withMask) const
    {
        auto stages = std::array {
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eVertex)
                .setModule(vert)
                .setPName("main"),
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eFragment)
                .setModule(frag)
                .setPName("main"),
        };

        auto vertexInput = vk::PipelineVertexInputStateCreateInfo();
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
                .setLineWidth(1.0f);
        auto dynamicStates = std::vector { vk::DynamicState::eViewport,
                                           vk::DynamicState::eScissor };
        auto dynamicState =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(
                dynamicStates);
        auto multisampling =
            vk::PipelineMultisampleStateCreateInfo()
                .setSampleShadingEnable(false)
                .setRasterizationSamples(vk::SampleCountFlagBits::e1);

        auto blendAttachment =
            vk::PipelineColorBlendAttachmentState()
                .setBlendEnable(true)
                .setSrcColorBlendFactor(additive ? vk::BlendFactor::eSrcAlpha
                                                 : vk::BlendFactor::eSrcAlpha)
                .setDstColorBlendFactor(
                    additive ? vk::BlendFactor::eOne
                             : vk::BlendFactor::eOneMinusSrcAlpha)
                .setColorBlendOp(vk::BlendOp::eAdd)
                .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
                .setDstAlphaBlendFactor(
                    additive ? vk::BlendFactor::eOne
                             : vk::BlendFactor::eOneMinusSrcAlpha)
                .setAlphaBlendOp(vk::BlendOp::eAdd)
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA);
        auto maskBlend =
            vk::PipelineColorBlendAttachmentState()
                .setBlendEnable(true)
                .setSrcColorBlendFactor(vk::BlendFactor::eOne)
                .setDstColorBlendFactor(vk::BlendFactor::eOne)
                .setColorBlendOp(vk::BlendOp::eMax)
                .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
                .setDstAlphaBlendFactor(vk::BlendFactor::eOne)
                .setAlphaBlendOp(vk::BlendOp::eMax)
                .setColorWriteMask(vk::ColorComponentFlagBits::eR);
        std::vector<vk::PipelineColorBlendAttachmentState> blendAttachments {
            blendAttachment
        };
        if (withMask)
            blendAttachments.push_back(maskBlend);
        auto blendState = vk::PipelineColorBlendStateCreateInfo()
                              .setLogicOpEnable(false)
                              .setAttachments(blendAttachments);

        const bool reverseZ =
            HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ);
        const auto compare =
            reverseZ ? vk::CompareOp::eGreater : vk::CompareOp::eLess;
        auto depthStencil =
            vk::PipelineDepthStencilStateCreateInfo()
                .setDepthTestEnable(depthTest)
                .setDepthWriteEnable(false)
                .setDepthCompareOp(compare)
                .setDepthBoundsTestEnable(false)
                .setStencilTestEnable(false);

        return mDevice->Get()
            .createGraphicsPipeline(
                mDevice->GetPipelineCache(),
                vk::GraphicsPipelineCreateInfo()
                    .setStages(stages)
                    .setPVertexInputState(&vertexInput)
                    .setPInputAssemblyState(&inputAssembly)
                    .setPViewportState(&viewportState)
                    .setPRasterizationState(&rasterizer)
                    .setPDepthStencilState(&depthStencil)
                    .setPMultisampleState(&multisampling)
                    .setPColorBlendState(&blendState)
                    .setPDynamicState(&dynamicState)
                    .setLayout(layout)
                    .setRenderPass(renderPass)
                    .setSubpass(0))
            .value;
    }

    skr::Arc<BillboardPass> BillboardPassBuilder::Build(
        const skr::Arc<SwapChain>&             swapChain,
        const std::span<const skr::Arc<Image>> depthImages,
        const vk::Extent2D                     renderExtent)
    {
        const auto depthFormat =
            mPhysicalDevice->GetDepthFormat(mWindowOptions->depthPrecision);
        auto hdrPass          = createHdrRenderPass(depthFormat);
        auto ldrPass          = createLdrRenderPass(depthFormat);
        auto offscreenLdrPass = createOffscreenLdrRenderPass(depthFormat);

        const auto& root       = mEngineOptions->shaderRoot;
        auto        loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };
        auto vertShader = loadShader("Billboard/billboard.vert.spv");
        auto connectedVertShader =
            loadShader("Billboard/billboard_connected.vert.spv");
        auto fragShader = loadShader("Billboard/billboard.frag.spv");
        // HDR pass only: also writes the reactive mask (attachment 2).
        auto fragHdrShader = loadShader("Billboard/billboard_hdr.frag.spv");

        auto instanceBinding =
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eVertex);

        auto connectedInstanceBinding =
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eVertex);

        auto bindings =
            std::array { instanceBinding, connectedInstanceBinding };
        auto setLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        // set=2: depth input attachment for soft particles.
        auto depthInputBinding =
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eInputAttachment)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment);
        auto depthInputSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(depthInputBinding));

        auto pushRange = vk::PushConstantRange()
                             .setStageFlags(vk::ShaderStageFlagBits::eVertex)
                             .setOffset(0)
                             .setSize(sizeof(BillboardPush));

        auto setLayouts =
            std::array { setLayout, mMaterials->GetBindlessLayout(),
                         depthInputSetLayout };
        auto pipelineLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(setLayouts)
                .setPushConstantRanges(pushRange));

        BillboardPass::Pipelines hdr {};
        BillboardPass::Pipelines ldr {};
        BillboardPass::Pipelines offscreenLdr {};
        BillboardPass::Pipelines hdrConnected {};
        BillboardPass::Pipelines ldrConnected {};
        BillboardPass::Pipelines offscreenLdrConnected {};
        auto                     v  = vertShader->Get();
        auto                     cv = connectedVertShader->Get();
        auto                     f  = fragShader->Get();
        auto                     fh = fragHdrShader->Get();
        hdr.alphaDepth =
            createPipeline(v, fh, pipelineLayout, hdrPass, false, true, true);
        hdr.alphaNoDepth =
            createPipeline(v, fh, pipelineLayout, hdrPass, false, false, true);
        hdr.addDepth =
            createPipeline(v, fh, pipelineLayout, hdrPass, true, true, true);
        hdr.addNoDepth =
            createPipeline(v, fh, pipelineLayout, hdrPass, true, false, true);
        ldr.alphaDepth =
            createPipeline(v, f, pipelineLayout, ldrPass, false, true);
        ldr.alphaNoDepth =
            createPipeline(v, f, pipelineLayout, ldrPass, false, false);
        ldr.addDepth =
            createPipeline(v, f, pipelineLayout, ldrPass, true, true);
        ldr.addNoDepth =
            createPipeline(v, f, pipelineLayout, ldrPass, true, false);
        offscreenLdr.alphaDepth =
            createPipeline(v, f, pipelineLayout, offscreenLdrPass, false, true);
        offscreenLdr.alphaNoDepth = createPipeline(
            v, f, pipelineLayout, offscreenLdrPass, false, false);
        offscreenLdr.addDepth =
            createPipeline(v, f, pipelineLayout, offscreenLdrPass, true, true);
        offscreenLdr.addNoDepth =
            createPipeline(v, f, pipelineLayout, offscreenLdrPass, true, false);
        hdrConnected.alphaDepth =
            createPipeline(cv, fh, pipelineLayout, hdrPass, false, true, true);
        hdrConnected.alphaNoDepth =
            createPipeline(cv, fh, pipelineLayout, hdrPass, false, false, true);
        hdrConnected.addDepth =
            createPipeline(cv, fh, pipelineLayout, hdrPass, true, true, true);
        hdrConnected.addNoDepth =
            createPipeline(cv, fh, pipelineLayout, hdrPass, true, false, true);
        ldrConnected.alphaDepth =
            createPipeline(cv, f, pipelineLayout, ldrPass, false, true);
        ldrConnected.alphaNoDepth =
            createPipeline(cv, f, pipelineLayout, ldrPass, false, false);
        ldrConnected.addDepth =
            createPipeline(cv, f, pipelineLayout, ldrPass, true, true);
        ldrConnected.addNoDepth =
            createPipeline(cv, f, pipelineLayout, ldrPass, true, false);
        offscreenLdrConnected.alphaDepth = createPipeline(
            cv, f, pipelineLayout, offscreenLdrPass, false, true);
        offscreenLdrConnected.alphaNoDepth = createPipeline(
            cv, f, pipelineLayout, offscreenLdrPass, false, false);
        offscreenLdrConnected.addDepth =
            createPipeline(cv, f, pipelineLayout, offscreenLdrPass, true, true);
        offscreenLdrConnected.addNoDepth = createPipeline(
            cv, f, pipelineLayout, offscreenLdrPass, true, false);

        mDevice->Get().destroyShaderModule(v);
        mDevice->Get().destroyShaderModule(cv);
        mDevice->Get().destroyShaderModule(f);
        mDevice->Get().destroyShaderModule(fh);

        constexpr auto maxQuads = BillboardDraw::kDefaultMaxQuads;
        constexpr auto maxConnectedQuads =
            BillboardDraw::kDefaultMaxConnectedQuads;
        const auto byteSize =
            static_cast<std::uint64_t>(maxQuads) * sizeof(BillboardGpuInstance);
        const auto connectedByteSize =
            static_cast<std::uint64_t>(maxConnectedQuads) *
            sizeof(ConnectedBillboardGpuInstance);

        const auto frameCount = mWindowOptions->frameCount;
        auto       poolSize   = vk::DescriptorPoolSize()
                                    .setType(vk::DescriptorType::eStorageBuffer)
                                    .setDescriptorCount(frameCount * 2);
        auto       pool       = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSize).setMaxSets(
                frameCount));

        std::vector<vk::DescriptorSetLayout> layouts(frameCount, setLayout);
        auto sets = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(pool)
                .setSetLayouts(layouts));

        std::vector<skr::Arc<Buffer>> buffers;
        buffers.reserve(frameCount);
        std::vector<skr::Arc<Buffer>> connectedBuffers;
        connectedBuffers.reserve(frameCount);
        std::vector<vk::WriteDescriptorSet>   writes;
        std::vector<vk::DescriptorBufferInfo> infos;
        infos.reserve(frameCount * 2);
        writes.reserve(frameCount * 2);
        for (std::uint32_t i = 0; i < frameCount; ++i)
        {
            buffers.push_back(BufferBuilder(mDevice)
                                  .SetUsage(BufferUsage::Storage)
                                  .SetSize(byteSize)
                                  .Build());
            connectedBuffers.push_back(BufferBuilder(mDevice)
                                           .SetUsage(BufferUsage::Storage)
                                           .SetSize(connectedByteSize)
                                           .Build());
            infos.push_back(vk::DescriptorBufferInfo()
                                .setBuffer(buffers.back()->Get())
                                .setOffset(0)
                                .setRange(byteSize));
            writes.push_back(
                vk::WriteDescriptorSet()
                    .setDstSet(sets[i])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(infos.back()));
            infos.push_back(vk::DescriptorBufferInfo()
                                .setBuffer(connectedBuffers.back()->Get())
                                .setOffset(0)
                                .setRange(connectedByteSize));
            writes.push_back(
                vk::WriteDescriptorSet()
                    .setDstSet(sets[i])
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(infos.back()));
        }
        mDevice->Get().updateDescriptorSets(writes, nullptr);

        const auto depthInputCount = mWindowOptions->frameCount;
        auto       depthInputPoolSize =
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eInputAttachment)
                .setDescriptorCount(depthInputCount);
        auto depthInputPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizes(depthInputPoolSize)
                .setMaxSets(depthInputCount));
        const std::vector depthInputLayouts(
            depthInputCount, depthInputSetLayout);

        BillboardPass::DepthInputResources depthInput {
            depthInputSetLayout, depthInputPool,
            mDevice->Get().allocateDescriptorSets(
                vk::DescriptorSetAllocateInfo()
                    .setDescriptorPool(depthInputPool)
                    .setSetLayouts(depthInputLayouts))
        };

        const auto outputExtent = swapChain->GetExtent();
        const bool scaled =
            renderExtent.width != 0 && renderExtent.height != 0 &&
            (renderExtent.width != outputExtent.width ||
             renderExtent.height != outputExtent.height);
        const auto extent = renderExtent.width != 0 && renderExtent.height != 0
                                ? renderExtent
                                : outputExtent;
        auto       pass   = skr::MakeArc<BillboardPass>(
            mDevice, mWindowOptions, mMaterials, hdrPass, ldrPass,
            offscreenLdrPass, pipelineLayout, setLayout, pool, sets,
            std::move(buffers), std::move(connectedBuffers), hdr, ldr,
            offscreenLdr, hdrConnected, ldrConnected, offscreenLdrConnected,
            std::vector<vk::Framebuffer> {}, extent, maxQuads,
            maxConnectedQuads, depthInput);

        pass->UpdateDepthInputs(depthImages);
        if (!scaled)
            pass->UpdateLdrDepth(depthImages, swapChain);
        return pass;
    }

} // namespace FREYA_NAMESPACE
