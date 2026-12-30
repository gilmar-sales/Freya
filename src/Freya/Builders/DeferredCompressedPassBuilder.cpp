#include "Freya/Builders/DeferredCompressedPassBuilder.hpp"
#include "Freya/Core/Gpu/ImpostorGpu.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Asset/LightingTechniqueRegistry.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"
#include "Freya/Internal/RenderFormats.hpp"
#include "Freya/Internal/VertexInput.hpp"

#include "Freya/Asset/Vertex.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"

namespace FREYA_NAMESPACE
{
    namespace
    {
        vk::DescriptorSetLayoutBinding cisBinding(std::uint32_t binding)
        {
            return vk::DescriptorSetLayoutBinding()
                .setBinding(binding)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment);
        }

        vk::DescriptorSetLayoutBinding uboBinding(std::uint32_t binding)
        {
            return vk::DescriptorSetLayoutBinding()
                .setBinding(binding)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment);
        }

        vk::DescriptorSetLayoutBinding ssboBinding(
            std::uint32_t        binding,
            vk::ShaderStageFlags stages = vk::ShaderStageFlagBits::eFragment)
        {
            return vk::DescriptorSetLayoutBinding()
                .setBinding(binding)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(stages);
        }

        vk::AttachmentDescription colorAttachment(
            vk::Format format, vk::ImageLayout finalLayout,
            vk::AttachmentLoadOp loadOp = vk::AttachmentLoadOp::eClear)
        {
            return vk::AttachmentDescription()
                .setFormat(format)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(loadOp)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eUndefined)
                .setFinalLayout(finalLayout);
        }
    } // namespace

    skr::Arc<DeferredCompressedPass> DeferredCompressedPassBuilder::Build(
        const skr::Arc<SwapChain>&, vk::Extent2D extent)
    {
        if (extent.width == 0 || extent.height == 0)
            extent = mSurface->QueryExtent();

        auto renderPass         = createGeometryRenderPass();
        auto lightingRenderPass = createLightingRenderPass();

        const auto& root       = mEngineOptions->shaderRoot;
        auto        loadShader = [&](const std::string& relative) {
            return mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build();
        };

        auto depthVert = loadShader("DeferredCompressed/depth.vert.spv");
        auto depthFrag = loadShader("DeferredCompressed/depth.frag.spv");
        auto gbufVert  = loadShader("DeferredCompressed/gbuffer.vert.spv");
        auto gbufFrag  = loadShader("DeferredCompressed/gbuffer.frag.spv");
        auto lightVert = loadShader("DeferredCompressed/lighting.vert.spv");
        auto lightingRegistry =
            mServiceProvider->GetService<LightingTechniqueRegistry>();
        const auto lightFragPath =
            lightingRegistry
                ? lightingRegistry->FragmentOrDefault()
                : std::string("DeferredCompressed/lighting.frag.spv");
        auto lightFrag = loadShader(lightFragPath);

        auto makeStage = [](vk::ShaderModule        module,
                            vk::ShaderStageFlagBits stage) {
            return vk::PipelineShaderStageCreateInfo()
                .setStage(stage)
                .setModule(module)
                .setPName("main");
        };

        auto depthStages = {
            makeStage(depthVert->Get(), vk::ShaderStageFlagBits::eVertex),
            makeStage(depthFrag->Get(), vk::ShaderStageFlagBits::eFragment)
        };
        auto gbufStages = {
            makeStage(gbufVert->Get(), vk::ShaderStageFlagBits::eVertex),
            makeStage(gbufFrag->Get(), vk::ShaderStageFlagBits::eFragment)
        };
        auto lightStages = {
            makeStage(lightVert->Get(), vk::ShaderStageFlagBits::eVertex),
            makeStage(lightFrag->Get(), vk::ShaderStageFlagBits::eFragment)
        };

        auto vertexBinding    = GetVertexBindingDescription();
        auto vertexAttributes = GetVertexAttributesDescription();

        auto vertexInputInfo =
            vk::PipelineVertexInputStateCreateInfo()
                .setVertexBindingDescriptions(vertexBinding)
                .setVertexAttributeDescriptions(vertexAttributes);

        auto emptyVertexInputInfo =
            vk::PipelineVertexInputStateCreateInfo()
                .setVertexBindingDescriptions({})
                .setVertexAttributeDescriptions({});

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

        auto fullscreenRasterizer =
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

        auto geometryDynamicStates =
            std::vector { vk::DynamicState::eViewport,
                          vk::DynamicState::eScissor,
                          vk::DynamicState::eCullMode };
        auto geometryDynamicState =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(
                geometryDynamicStates);

        auto multisampling =
            vk::PipelineMultisampleStateCreateInfo()
                .setSampleShadingEnable(false)
                .setRasterizationSamples(vk::SampleCountFlagBits::e1);

        auto noBlendAttachment =
            vk::PipelineColorBlendAttachmentState()
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA)
                .setBlendEnable(false);

        auto additiveBlendAttachment =
            vk::PipelineColorBlendAttachmentState()
                .setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                   vk::ColorComponentFlagBits::eG |
                                   vk::ColorComponentFlagBits::eB |
                                   vk::ColorComponentFlagBits::eA)
                .setBlendEnable(true)
                .setSrcColorBlendFactor(vk::BlendFactor::eOne)
                .setDstColorBlendFactor(vk::BlendFactor::eOne)
                .setColorBlendOp(vk::BlendOp::eAdd)
                .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
                .setDstAlphaBlendFactor(vk::BlendFactor::eOne)
                .setAlphaBlendOp(vk::BlendOp::eAdd);

        auto depthPrepassDepthStencil =
            vk::PipelineDepthStencilStateCreateInfo()
                .setDepthTestEnable(true)
                .setDepthWriteEnable(true)
                .setDepthCompareOp(
                    HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                        ? vk::CompareOp::eGreater
                        : vk::CompareOp::eLess);

        auto gbufferDepthStencil =
            vk::PipelineDepthStencilStateCreateInfo()
                .setDepthTestEnable(true)
                .setDepthWriteEnable(false)
                .setDepthCompareOp(
                    HasFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ)
                        ? vk::CompareOp::eGreaterOrEqual
                        : vk::CompareOp::eLessOrEqual);

        auto noDepthStencil = vk::PipelineDepthStencilStateCreateInfo()
                                  .setDepthTestEnable(false)
                                  .setDepthWriteEnable(false);

        auto uboPoolSize = vk::DescriptorPoolSize()
                               .setType(vk::DescriptorType::eUniformBuffer)
                               .setDescriptorCount(mWindowOptions->frameCount);
        auto descriptorPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizeCount(1)
                .setPPoolSizes(&uboPoolSize)
                .setMaxSets(mWindowOptions->frameCount));

        auto uboLayoutBinding =
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eVertex |
                               vk::ShaderStageFlagBits::eFragment);

        auto frameLayouts = std::vector<vk::DescriptorSetLayout> {};
        for (auto i = 0u; i < mWindowOptions->frameCount; i++)
        {
            frameLayouts.push_back(mDevice->Get().createDescriptorSetLayout(
                vk::DescriptorSetLayoutCreateInfo().setBindings(
                    uboLayoutBinding)));
        }

        auto descriptorSets = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setSetLayouts(frameLayouts)
                .setDescriptorPool(descriptorPool));

        auto& samplerLayout = mMaterialResources->GetBindlessLayout();

        auto uniformBuffer =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Uniform)
                .SetSize(sizeof(ProjectionUniformBuffer) *
                         mWindowOptions->frameCount)
                .Build();

        for (auto i = 0u; i < mWindowOptions->frameCount; i++)
        {
            auto bufInfo = vk::DescriptorBufferInfo()
                               .setBuffer(uniformBuffer->Get())
                               .setOffset(sizeof(ProjectionUniformBuffer) * i)
                               .setRange(sizeof(ProjectionUniformBuffer));
            auto writer =
                vk::WriteDescriptorSet()
                    .setDstSet(descriptorSets[i])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(bufInfo);
            mDevice->Get().updateDescriptorSets(1, &writer, 0, nullptr);
        }

        const auto vertexPipelineSetLayouts = std::array {
            frameLayouts[0],
            samplerLayout,
            mBoneResources->GetLayout(),
        };
        auto vertexPipelineLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(
                vertexPipelineSetLayouts));

        auto createImage =
            [&](ImageUsage                usage,
                std::optional<vk::Format> format = std::nullopt) {
                auto builder =
                    mServiceProvider->GetService<ImageBuilder>()
                        ->SetUsage(usage)
                        .SetWidth(extent.width)
                        .SetHeight(extent.height)
                        .SetSamples(vk::SampleCountFlagBits::e1);
                if (format.has_value())
                    builder.SetFormat(format.value());
                return builder.Build();
            };

        // One full G-buffer set per flight slot so concurrently
        // executing frames never share attachments.
        auto slotImages = std::vector<GBufferSlotImages> {};
        slotImages.reserve(mWindowOptions->frameCount);
        for (std::uint32_t i = 0; i < mWindowOptions->frameCount; ++i)
        {
            slotImages.push_back(GBufferSlotImages {
                .albedo     = createImage(ImageUsage::GBufferAlbedo),
                .normal     = createImage(ImageUsage::GBufferNormal),
                .pbr        = createImage(ImageUsage::GBufferPbr),
                .sceneColor = createImage(ImageUsage::GBufferSceneColor),
                .velocity   = createImage(ImageUsage::GBufferVelocity),
                .depth      = createImage(ImageUsage::Depth),
            });
        }

        auto gbufferSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eNearest)
                .setMinFilter(vk::Filter::eNearest)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

        auto lightingBindings = std::array {
            cisBinding(0),
            cisBinding(1),
            cisBinding(2),
            cisBinding(3),
            uboBinding(4),
            uboBinding(5),
            cisBinding(6),
            cisBinding(7),
            cisBinding(8),
            cisBinding(9),
            cisBinding(10),
            cisBinding(15),
            cisBinding(16),
            cisBinding(17),
            uboBinding(18),
            ssboBinding(19),
            ssboBinding(20),
            uboBinding(21),
            ssboBinding(22),
            vk::DescriptorSetLayoutBinding()
                .setBinding(23)
                .setDescriptorType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(1)
                .setStageFlags(vk::ShaderStageFlagBits::eFragment),
            cisBinding(24),
            ssboBinding(25),
            ssboBinding(26),
            cisBinding(27), // emissive copy (debug view only)
            cisBinding(28), // froxel volumetric fog (vol_integrate.comp)
            cisBinding(29).setDescriptorCount(kMaxReflectionProbes),
            uboBinding(30), // reflection probe boxes
        };
        // The froxel inject and integrate compute passes read this set too
        // (set 0), so every binding must be visible to the compute stage.
        for (auto& binding : lightingBindings)
            binding.setStageFlags(
                binding.stageFlags | vk::ShaderStageFlagBits::eCompute);

        auto lightingSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(lightingBindings));

        std::array lightingPoolSizes = {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(
                    (15 + kMaxReflectionProbes) * mWindowOptions->frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(5 * mWindowOptions->frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(5 * mWindowOptions->frameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageImage)
                .setDescriptorCount(mWindowOptions->frameCount),
        };

        auto lightCull =
            createLightCull(extent, slotImages, uniformBuffer, gbufferSampler);

        auto lightingDescriptorPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo()
                .setPoolSizeCount(
                    static_cast<std::uint32_t>(lightingPoolSizes.size()))
                .setPPoolSizes(lightingPoolSizes.data())
                .setMaxSets(mWindowOptions->frameCount));

        auto lightingSetLayouts = std::vector<vk::DescriptorSetLayout>(
            mWindowOptions->frameCount, lightingSetLayout);
        auto lightingSets = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(lightingDescriptorPool)
                .setSetLayouts(lightingSetLayouts));

        auto makeCisInfo = [&](vk::ImageView view, vk::ImageLayout layout) {
            return vk::DescriptorImageInfo()
                .setSampler(gbufferSampler)
                .setImageView(view)
                .setImageLayout(layout);
        };

        const auto slotSampleInfos = [&](const GBufferSlotImages& slot) {
            return std::array {
                makeCisInfo(slot.depth->GetImageView(),
                            vk::ImageLayout::eDepthStencilReadOnlyOptimal),
                makeCisInfo(slot.albedo->GetImageView(),
                            vk::ImageLayout::eShaderReadOnlyOptimal),
                makeCisInfo(slot.normal->GetImageView(),
                            vk::ImageLayout::eShaderReadOnlyOptimal),
                makeCisInfo(slot.pbr->GetImageView(),
                            vk::ImageLayout::eShaderReadOnlyOptimal),
                makeCisInfo(slot.velocity->GetImageView(),
                            vk::ImageLayout::eShaderReadOnlyOptimal),
            };
        };

        auto irradianceInfo =
            vk::DescriptorImageInfo()
                .setSampler(mIblService->GetIrradianceSampler())
                .setImageView(mIblService->GetIrradianceMap()->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        auto prefilterInfo =
            vk::DescriptorImageInfo()
                .setSampler(mIblService->GetEnvironmentSampler())
                .setImageView(mIblService->GetEnvironmentMap()->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        auto brdfInfo =
            vk::DescriptorImageInfo()
                .setSampler(mIblService->GetBrdfSampler())
                .setImageView(mIblService->GetBrdfLut()->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        auto ltcMatInfo =
            vk::DescriptorImageInfo()
                .setSampler(mIblService->GetLtcSampler())
                .setImageView(mIblService->GetLtcMatrixMap()->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);
        auto ltcAmplInfo =
            vk::DescriptorImageInfo()
                .setSampler(mIblService->GetLtcSampler())
                .setImageView(mIblService->GetLtcAmplMap()->GetImageView())
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal);

        for (std::uint32_t frameIndex = 0;
             frameIndex < mWindowOptions->frameCount; ++frameIndex)
        {
            const auto set = lightingSets[frameIndex];

            const auto  slotInfos = slotSampleInfos(slotImages[frameIndex]);
            const auto& depthSampleInfo    = slotInfos[0];
            const auto& albedoSampleInfo   = slotInfos[1];
            const auto& normalSampleInfo   = slotInfos[2];
            const auto& pbrSampleInfo      = slotInfos[3];
            const auto& velocitySampleInfo = slotInfos[4];

            auto cameraBufInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(uniformBuffer->Get())
                    .setOffset(sizeof(ProjectionUniformBuffer) * frameIndex)
                    .setRange(sizeof(ProjectionUniformBuffer));

            // Placeholder: the real emissive copy only exists while the
            // Emissive debug view is active (DeferredCompressedPass swaps it
            // in). Albedo is always in ShaderReadOnlyOptimal during lighting.
            const auto emissiveInfo =
                makeCisInfo(slotImages[frameIndex].albedo->GetImageView(),
                            vk::ImageLayout::eShaderReadOnlyOptimal);

            auto gbufferWrites = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(0)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(depthSampleInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(1)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(albedoSampleInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(2)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(normalSampleInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(3)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(pbrSampleInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(16)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(velocitySampleInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(4)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(cameraBufInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(27)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(emissiveInfo),
            };
            mDevice->Get().updateDescriptorSets(
                static_cast<uint32_t>(gbufferWrites.size()),
                gbufferWrites.data(), 0, nullptr);

            auto lightBufferInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(LightServiceGpu::Buffer(*mLightService)->Get())
                    .setOffset(frameIndex * sizeof(LightUniformBuffer))
                    .setRange(sizeof(LightUniformBuffer));
            auto lightWrite =
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(5)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(lightBufferInfo);
            mDevice->Get().updateDescriptorSets(1, &lightWrite, 0, nullptr);

            const auto lightDataInfo =
                LightServiceGpu::LightDataInfo(*mLightService, frameIndex);
            const auto tileInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(lightCull.tiles->Get())
                    .setOffset(0)
                    .setRange(vk::WholeSize);
            const std::array lightListWrites {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(19)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(lightDataInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(20)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(tileInfo),
            };
            mDevice->Get().updateDescriptorSets(lightListWrites, nullptr);

            const auto& vsmMap   = mShadowPass->GetVirtualShadowMap();
            const auto  vsmUbo   = vsmMap->UniformInfo(frameIndex);
            const auto  vsmTable = vsmMap->PageTableInfo();
            const auto  vsmPool  = vk::DescriptorImageInfo(
                {}, vsmMap->PoolView(), vk::ImageLayout::eGeneral);
            const auto vsmPoolTex = vk::DescriptorImageInfo(
                vsmMap->PoolSampler(), vsmMap->PoolView(),
                vk::ImageLayout::eGeneral);
            const auto       vsmLevels = vsmMap->LevelsInfo(frameIndex);
            const auto       vsmViews  = vsmMap->LightViewsInfo(frameIndex);
            const std::array vsmWrites {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(25)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(vsmLevels),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(26)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(vsmViews),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(24)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(vsmPoolTex),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(21)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setBufferInfo(vsmUbo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(22)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(vsmTable),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(23)
                    .setDescriptorType(vk::DescriptorType::eStorageImage)
                    .setImageInfo(vsmPool),
            };
            mDevice->Get().updateDescriptorSets(vsmWrites, nullptr);

            auto iblWrites = std::array {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(6)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(irradianceInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(7)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(prefilterInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(8)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(brdfInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(9)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(ltcMatInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(10)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setDescriptorCount(1)
                    .setImageInfo(ltcAmplInfo),
            };
            mDevice->Get().updateDescriptorSets(
                static_cast<std::uint32_t>(iblWrites.size()), iblWrites.data(),
                0, nullptr);

            auto irradianceShInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(mIblService->GetIrradianceShBuffer()->Get())
                    .setOffset(0)
                    .setRange(vk::WholeSize);
            auto irradianceShWrite =
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(18)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setDescriptorCount(1)
                    .setBufferInfo(irradianceShInfo);
            mDevice->Get().updateDescriptorSets(
                1, &irradianceShWrite, 0, nullptr);

            const auto probeMaps = mIblService->GetProbeMapInfos();
            const auto probeBlock =
                vk::DescriptorBufferInfo()
                    .setBuffer(mIblService->GetProbeBuffer()->Get())
                    .setOffset(0)
                    .setRange(vk::WholeSize);
            const std::array probeWrites {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(29)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(probeMaps),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(30)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setBufferInfo(probeBlock),
            };
            mDevice->Get().updateDescriptorSets(probeWrites, nullptr);
        }

        auto lightingPushRange =
            vk::PushConstantRange()
                .setStageFlags(vk::ShaderStageFlagBits::eFragment)
                .setOffset(0)
                .setSize(sizeof(std::uint32_t) * 4);

        auto fullscreenPipelineLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(lightingSetLayout)
                .setPushConstantRanges(lightingPushRange));

        auto depthAttributes = GetVertexDepthAttributesDescription();
        auto depthVertexInputInfo =
            vk::PipelineVertexInputStateCreateInfo()
                .setVertexBindingDescriptions(vertexBinding)
                .setVertexAttributeDescriptions(depthAttributes);

        auto depthInfoPipe =
            vk::GraphicsPipelineCreateInfo()
                .setStages(depthStages)
                .setPVertexInputState(&depthVertexInputInfo)
                .setPInputAssemblyState(&inputAssembly)
                .setPViewportState(&viewportState)
                .setPRasterizationState(&rasterizer)
                .setPDepthStencilState(&depthPrepassDepthStencil)
                .setPMultisampleState(&multisampling)
                .setPDynamicState(&geometryDynamicState)
                .setLayout(vertexPipelineLayout)
                .setRenderPass(renderPass)
                .setSubpass(DefDepthPrePass);

        auto gbufferBlendAttachments =
            std::vector { noBlendAttachment, noBlendAttachment,
                          noBlendAttachment, noBlendAttachment,
                          noBlendAttachment };
        auto gbufferBlendState =
            vk::PipelineColorBlendStateCreateInfo()
                .setLogicOpEnable(false)
                .setAttachments(gbufferBlendAttachments);

        auto gbufferInfo =
            vk::GraphicsPipelineCreateInfo()
                .setStages(gbufStages)
                .setPVertexInputState(&vertexInputInfo)
                .setPInputAssemblyState(&inputAssembly)
                .setPViewportState(&viewportState)
                .setPRasterizationState(&rasterizer)
                .setPDepthStencilState(&gbufferDepthStencil)
                .setPMultisampleState(&multisampling)
                .setPColorBlendState(&gbufferBlendState)
                .setPDynamicState(&geometryDynamicState)
                .setLayout(vertexPipelineLayout)
                .setRenderPass(renderPass)
                .setSubpass(DefGBufferPass);

        // The G-buffer left emissive surfaces in the target as authored: the
        // blend exposes them while it adds the lit color, already exposed.
        // Pixels the lighting discards (unlit) stay as they are.
        auto lightingBlend = additiveBlendAttachment;
        lightingBlend.setDstColorBlendFactor(vk::BlendFactor::eConstantColor);
        auto lightingBlendState =
            vk::PipelineColorBlendStateCreateInfo()
                .setLogicOpEnable(false)
                .setAttachments(lightingBlend);
        const auto lightingDynamicStates =
            std::array { vk::DynamicState::eViewport,
                         vk::DynamicState::eScissor,
                         vk::DynamicState::eBlendConstants };
        const auto lightingDynamicState =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(
                lightingDynamicStates);

        auto lightingInfo =
            vk::GraphicsPipelineCreateInfo()
                .setStages(lightStages)
                .setPVertexInputState(&emptyVertexInputInfo)
                .setPInputAssemblyState(&inputAssembly)
                .setPViewportState(&viewportState)
                .setPRasterizationState(&fullscreenRasterizer)
                .setPDepthStencilState(&noDepthStencil)
                .setPMultisampleState(&multisampling)
                .setPColorBlendState(&lightingBlendState)
                .setPDynamicState(&lightingDynamicState)
                .setLayout(fullscreenPipelineLayout)
                .setRenderPass(lightingRenderPass)
                .setSubpass(0);

        auto depthPipeline =
            mDevice->Get()
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(), depthInfoPipe)
                .value;
        auto gbufferPipeline =
            mDevice->Get()
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(), gbufferInfo)
                .value;

        // Impostors: G-buffer subpass, no vertex input, own depth write (the
        // prepass does not draw them).
        const auto impostorSetLayout  = CreateImpostorSetLayout(mDevice->Get());
        const auto impostorSetLayouts = std::array {
            frameLayouts[0],
            samplerLayout,
            impostorSetLayout,
        };
        const auto impostorLayout = mDevice->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(impostorSetLayouts));
        auto impostorVert   = loadShader("Impostor/impostor.vert.spv");
        auto impostorFrag   = loadShader("Impostor/impostor.frag.spv");
        auto impostorStages = std::array {
            makeStage(impostorVert->Get(), vk::ShaderStageFlagBits::eVertex),
            makeStage(impostorFrag->Get(), vk::ShaderStageFlagBits::eFragment)
        };
        auto impostorDepth = gbufferDepthStencil;
        impostorDepth.setDepthWriteEnable(true);
        auto impostorInfo = gbufferInfo;
        impostorInfo.setStages(impostorStages)
            .setPVertexInputState(&emptyVertexInputInfo)
            .setPDepthStencilState(&impostorDepth)
            .setPDynamicState(&dynamicState)
            .setLayout(impostorLayout);
        const auto impostorPipeline =
            mDevice->Get()
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(), impostorInfo)
                .value;

        auto destroyShader = [&](const skr::Arc<ShaderModule>& mod) {
            if (mod)
                mDevice->Get().destroyShaderModule(mod->Get());
        };

        std::vector<vk::Pipeline> gbufferTechniques;
        gbufferTechniques.push_back(gbufferPipeline);

        auto techniqueRegistry =
            mServiceProvider->GetService<MaterialTechniqueRegistry>();
        if (techniqueRegistry)
        {
            for (const auto& entry : techniqueRegistry->Entries())
            {
                auto techFrag = loadShader(entry.fragmentRelative);
                if (!techFrag)
                    continue;
                auto techStages = std::array {
                    vk::PipelineShaderStageCreateInfo()
                        .setStage(vk::ShaderStageFlagBits::eVertex)
                        .setModule(gbufVert->Get())
                        .setPName("main"),
                    vk::PipelineShaderStageCreateInfo()
                        .setStage(vk::ShaderStageFlagBits::eFragment)
                        .setModule(techFrag->Get())
                        .setPName("main"),
                };
                auto techInfo = gbufferInfo;
                techInfo.setStages(techStages);
                auto techPipe = mDevice->Get()
                                    .createGraphicsPipeline(
                                        mDevice->GetPipelineCache(), techInfo)
                                    .value;
                gbufferTechniques.push_back(techPipe);
                destroyShader(techFrag);
            }
        }

        // Built-in terrain technique, in the slot the registry never gives.
        if (auto terrainFrag = loadShader("Material/terrain.frag.spv"))
        {
            auto terrainStages = std::array {
                makeStage(gbufVert->Get(), vk::ShaderStageFlagBits::eVertex),
                makeStage(terrainFrag->Get(),
                          vk::ShaderStageFlagBits::eFragment)
            };
            auto terrainInfo = gbufferInfo;
            terrainInfo.setStages(terrainStages);
            gbufferTechniques.resize(kTerrainTechnique + 1);
            gbufferTechniques[kTerrainTechnique] =
                mDevice->Get()
                    .createGraphicsPipeline(
                        mDevice->GetPipelineCache(), terrainInfo)
                    .value;
            destroyShader(terrainFrag);
        }

        auto lightingPipeline =
            mDevice->Get()
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(), lightingInfo)
                .value;

        destroyShader(impostorVert);
        destroyShader(impostorFrag);
        destroyShader(depthVert);
        destroyShader(depthFrag);
        destroyShader(gbufVert);
        destroyShader(gbufFrag);
        destroyShader(lightVert);
        destroyShader(lightFrag);

        auto framebuffers         = std::vector<vk::Framebuffer> {};
        auto lightingFramebuffers = std::vector<vk::Framebuffer> {};
        framebuffers.reserve(mWindowOptions->frameCount);
        lightingFramebuffers.reserve(mWindowOptions->frameCount);

        for (const auto& slot : slotImages)
        {
            auto attachments = std::vector<vk::ImageView> {
                slot.depth->GetImageView(),      slot.albedo->GetImageView(),
                slot.normal->GetImageView(),     slot.pbr->GetImageView(),
                slot.sceneColor->GetImageView(), slot.velocity->GetImageView(),
            };
            framebuffers.push_back(mDevice->Get().createFramebuffer(
                vk::FramebufferCreateInfo()
                    .setRenderPass(renderPass)
                    .setAttachments(attachments)
                    .setWidth(extent.width)
                    .setHeight(extent.height)
                    .setLayers(1)));

            lightingFramebuffers.push_back(mDevice->Get().createFramebuffer(
                vk::FramebufferCreateInfo()
                    .setRenderPass(lightingRenderPass)
                    .setAttachments(slot.sceneColor->GetImageView())
                    .setWidth(extent.width)
                    .setHeight(extent.height)
                    .setLayers(1)));
        }

        auto pass = skr::MakeArc<DeferredCompressedPass>(
            mDevice, mWindowOptions, mSurface, renderPass, vertexPipelineLayout,
            fullscreenPipelineLayout, depthPipeline,
            std::move(gbufferTechniques), lightingPipeline, uniformBuffer,
            frameLayouts, descriptorSets, descriptorPool, slotImages,
            framebuffers, lightingRenderPass, lightingFramebuffers,
            lightingSetLayout, lightingDescriptorPool, lightingSets,
            mMaterialResources, mBoneResources, gbufferSampler, extent,
            std::move(lightCull),
            // Non-owning: the pass lives inside this provider's scope; an
            // owning capture would keep a closed window alive for ever.
            [provider = mServiceProvider.get(), extent]() {
                return provider->GetService<ImageBuilder>()
                    ->SetUsage(ImageUsage::GBufferSceneColor)
                    .SetWidth(extent.width)
                    .SetHeight(extent.height)
                    .SetSamples(vk::SampleCountFlagBits::e1)
                    .Build();
            });
        pass->SetImpostorPipeline(
            impostorPipeline, impostorLayout, impostorSetLayout);
        return pass;
    }

    LightCullResources DeferredCompressedPassBuilder::createLightCull(
        const vk::Extent2D                    extent,
        const std::vector<GBufferSlotImages>& slotImages,
        const skr::Arc<Buffer>&               uniformBuffer,
        const vk::Sampler                     depthSampler) const
    {
        auto& device = mDevice->Get();

        LightCullResources cull {};
        cull.tileCountX = (extent.width + kLightTileSize - 1u) / kLightTileSize;
        cull.tileCountY =
            (extent.height + kLightTileSize - 1u) / kLightTileSize;

        const vk::DeviceSize tileBytes =
            static_cast<vk::DeviceSize>(cull.tileCountX) * cull.tileCountY *
            kLightTileStride * sizeof(std::uint32_t);
        cull.tiles = BufferBuilder(mDevice)
                         .SetUsage(BufferUsage::Storage)
                         .SetDeviceLocal()
                         .SetSize(std::max<vk::DeviceSize>(tileBytes, 16u))
                         .Build();

        constexpr auto   compute = vk::ShaderStageFlagBits::eCompute;
        const std::array bindings {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setStageFlags(compute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setStageFlags(compute),
            vk::DescriptorSetLayoutBinding()
                .setBinding(2)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setStageFlags(compute),
            ssboBinding(3, compute),
            ssboBinding(4, compute),
        };
        cull.setLayout = device.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        const auto       frames = mWindowOptions->frameCount;
        const std::array poolSizes {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(frames),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(2 * frames),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(2 * frames),
        };
        cull.descriptorPool = device.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                frames));

        const std::vector layouts(frames, cull.setLayout);
        cull.sets = device.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(cull.descriptorPool)
                .setSetLayouts(layouts));

        const auto lightHeader = LightServiceGpu::Buffer(*mLightService);
        for (std::uint32_t frame = 0; frame < frames; ++frame)
        {
            const auto depthInfo =
                vk::DescriptorImageInfo()
                    .setSampler(depthSampler)
                    .setImageView(slotImages[frame].depth->GetImageView())
                    .setImageLayout(
                        vk::ImageLayout::eDepthStencilReadOnlyOptimal);
            const auto cameraInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(uniformBuffer->Get())
                    .setOffset(sizeof(ProjectionUniformBuffer) * frame)
                    .setRange(sizeof(ProjectionUniformBuffer));
            const auto headerInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(lightHeader->Get())
                    .setOffset(sizeof(LightUniformBuffer) * frame)
                    .setRange(sizeof(LightUniformBuffer));
            const auto dataInfo =
                LightServiceGpu::LightDataInfo(*mLightService, frame);
            const auto tileInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(cull.tiles->Get())
                    .setOffset(0)
                    .setRange(vk::WholeSize);

            const auto       set = cull.sets[frame];
            const std::array writes {
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(0)
                    .setDescriptorType(
                        vk::DescriptorType::eCombinedImageSampler)
                    .setImageInfo(depthInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setBufferInfo(cameraInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(2)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setBufferInfo(headerInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(3)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(dataInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(4)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(tileInfo),
            };
            device.updateDescriptorSets(writes, nullptr);
        }

        // invProjection, extent, tile count, flags (light_cull.comp).
        const auto pushRange =
            vk::PushConstantRange().setStageFlags(compute).setOffset(0).setSize(
                sizeof(Mat4) + 4 * sizeof(std::uint32_t));
        cull.pipelineLayout = device.createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(cull.setLayout)
                .setPushConstantRanges(pushRange));

        const auto shader =
            mServiceProvider->GetService<ShaderModuleBuilder>()
                ->SetFilePath(mEngineOptions->shaderRoot +
                              "/DeferredCompressed/light_cull.comp.spv")
                .Build();
        const auto stage =
            vk::PipelineShaderStageCreateInfo()
                .setStage(compute)
                .setModule(shader->Get())
                .setPName("main");
        cull.pipeline =
            device
                .createComputePipeline(
                    mDevice->GetPipelineCache(),
                    vk::ComputePipelineCreateInfo().setStage(stage).setLayout(
                        cull.pipelineLayout))
                .value;
        device.destroyShaderModule(shader->Get());
        return cull;
    }

    vk::RenderPass DeferredCompressedPassBuilder::createGeometryRenderPass()
        const
    {
        auto attachments = std::vector<vk::AttachmentDescription> {
            vk::AttachmentDescription()
                .setFormat(mPhysicalDevice->GetDepthFormat(
                    mWindowOptions->depthPrecision))
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eClear)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eUndefined)
                .setFinalLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal),
            colorAttachment(RenderFormats::GBufferAlbedo,
                            vk::ImageLayout::eShaderReadOnlyOptimal),
            colorAttachment(RenderFormats::GBufferNormal,
                            vk::ImageLayout::eShaderReadOnlyOptimal),
            // RT2 is only read by lighting after its sky test, so it needs
            // no clear. RT0/RT1 stay cleared: SSAO blur, cel and outline
            // sample neighbouring (possibly sky) texels of them.
            colorAttachment(RenderFormats::GBufferPbr,
                            vk::ImageLayout::eShaderReadOnlyOptimal,
                            vk::AttachmentLoadOp::eDontCare),
            colorAttachment(RenderFormats::GBufferSceneColor,
                            vk::ImageLayout::eColorAttachmentOptimal),
            colorAttachment(RenderFormats::GBufferVelocity,
                            vk::ImageLayout::eShaderReadOnlyOptimal),
        };

        auto depthAttRef =
            vk::AttachmentReference()
                .setAttachment(DefDepthAttachment)
                .setLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal);

        auto gbufferColorRefs = std::vector {
            vk::AttachmentReference()
                .setAttachment(DefAlbedoAttachment)
                .setLayout(vk::ImageLayout::eColorAttachmentOptimal),
            vk::AttachmentReference()
                .setAttachment(DefNormalAttachment)
                .setLayout(vk::ImageLayout::eColorAttachmentOptimal),
            vk::AttachmentReference()
                .setAttachment(DefPbrAttachment)
                .setLayout(vk::ImageLayout::eColorAttachmentOptimal),
            vk::AttachmentReference()
                .setAttachment(DefSceneColorAttachment)
                .setLayout(vk::ImageLayout::eColorAttachmentOptimal),
            vk::AttachmentReference()
                .setAttachment(DefVelocityAttachment)
                .setLayout(vk::ImageLayout::eColorAttachmentOptimal),
        };

        auto subpasses = std::vector<vk::SubpassDescription> {
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setPDepthStencilAttachment(&depthAttRef),
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(gbufferColorRefs)
                .setPDepthStencilAttachment(&depthAttRef),
        };

        auto dependencies = std::vector<vk::SubpassDependency> {
            vk::SubpassDependency()
                .setSrcSubpass(vk::SubpassExternal)
                .setDstSubpass(DefDepthPrePass)
                .setSrcStageMask(vk::PipelineStageFlagBits::eEarlyFragmentTests)
                .setDstStageMask(vk::PipelineStageFlagBits::eEarlyFragmentTests)
                .setSrcAccessMask(vk::AccessFlagBits::eNone)
                .setDstAccessMask(
                    vk::AccessFlagBits::eDepthStencilAttachmentWrite),
            vk::SubpassDependency()
                .setSrcSubpass(DefDepthPrePass)
                .setDstSubpass(DefGBufferPass)
                .setSrcStageMask(vk::PipelineStageFlagBits::eLateFragmentTests)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eEarlyFragmentTests |
                    vk::PipelineStageFlagBits::eLateFragmentTests |
                    vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(
                    vk::AccessFlagBits::eDepthStencilAttachmentWrite)
                .setDstAccessMask(
                    vk::AccessFlagBits::eDepthStencilAttachmentRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentWrite |
                    vk::AccessFlagBits::eShaderRead)
                .setDependencyFlags(vk::DependencyFlagBits::eByRegion),
            vk::SubpassDependency()
                .setSrcSubpass(DefGBufferPass)
                .setDstSubpass(vk::SubpassExternal)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eLateFragmentTests)
                .setDstStageMask(vk::PipelineStageFlagBits::eComputeShader |
                                 vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(
                    vk::AccessFlagBits::eColorAttachmentWrite |
                    vk::AccessFlagBits::eDepthStencilAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDependencyFlags(vk::DependencyFlagBits::eByRegion),
        };

        return mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachments)
                .setSubpasses(subpasses)
                .setDependencies(dependencies));
    }

    vk::RenderPass DeferredCompressedPassBuilder::createLightingRenderPass()
        const
    {
        auto sceneColorAttachment =
            vk::AttachmentDescription()
                .setFormat(RenderFormats::GBufferSceneColor)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setLoadOp(vk::AttachmentLoadOp::eLoad)
                .setStoreOp(vk::AttachmentStoreOp::eStore)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setInitialLayout(vk::ImageLayout::eColorAttachmentOptimal)
                .setFinalLayout(vk::ImageLayout::eShaderReadOnlyOptimal);

        auto sceneColorRef =
            vk::AttachmentReference().setAttachment(0).setLayout(
                vk::ImageLayout::eColorAttachmentOptimal);

        auto subpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(sceneColorRef);

        auto dependency =
            vk::SubpassDependency()
                .setSrcSubpass(vk::SubpassExternal)
                .setDstSubpass(0)
                .setSrcStageMask(
                    vk::PipelineStageFlagBits::eComputeShader |
                    vk::PipelineStageFlagBits::eColorAttachmentOutput)
                .setDstStageMask(
                    vk::PipelineStageFlagBits::eColorAttachmentOutput |
                    vk::PipelineStageFlagBits::eFragmentShader)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eColorAttachmentWrite)
                .setDstAccessMask(vk::AccessFlagBits::eColorAttachmentRead |
                                  vk::AccessFlagBits::eColorAttachmentWrite);

        return mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(sceneColorAttachment)
                .setSubpasses(subpass)
                .setDependencies(dependency));
    }

} // namespace FREYA_NAMESPACE
