#include "Freya/Core/Passes/ShaderPassHost.hpp"

#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/EngineOptions.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>

namespace FREYA_NAMESPACE
{
    struct ShaderPassBase::Impl
    {
        ShaderPassDesc                 desc;
        std::size_t                    paramsSize = 0;
        bool                           enabled    = true;
        vk::DescriptorSetLayout        setLayout {};
        vk::PipelineLayout             pipelineLayout {};
        vk::Pipeline                   pipeline {};
        vk::DescriptorPool             pool {};
        std::vector<vk::DescriptorSet> sets;
        std::vector<skr::Arc<Buffer>>  frameBuffers;
        std::vector<skr::Arc<Buffer>>  paramBuffers;
    };

    struct ComputeQueryBase::Impl
    {
        struct Slot
        {
            skr::Arc<Buffer>       frame;
            skr::Arc<Buffer>       params;
            skr::Arc<Buffer>       input;
            skr::Arc<Buffer>       output;
            skr::Arc<Buffer>       readback;
            std::vector<std::byte> inputs;
            std::size_t            count     = 0;
            float                  time      = 0.0f;
            bool                   recorded  = false;
            bool                   submitted = false;
        };

        ComputeQueryDesc desc;
        std::size_t      inputSize  = 0;
        std::size_t      outputSize = 0;
        std::size_t      paramsSize = 0;

        std::vector<std::byte> pending;
        std::size_t            pendingCount = 0;
        float                  pendingTime  = 0.0f;

        std::uint32_t latencyFrames = 0;
        float         frameSeconds  = 1.0f / 60.0f;

        vk::DescriptorSetLayout        setLayout {};
        vk::PipelineLayout             pipelineLayout {};
        vk::Pipeline                   pipeline {};
        vk::DescriptorPool             pool {};
        std::vector<vk::DescriptorSet> sets;
        std::vector<Slot>              slots;
    };

    ShaderPassBase::ShaderPassBase(ShaderPassDesc    desc,
                                   const std::size_t paramsSize) :
        mImpl(std::make_unique<Impl>())
    {
        mImpl->desc       = std::move(desc);
        mImpl->paramsSize = paramsSize;
    }

    ShaderPassBase::~ShaderPassBase() = default;

    const ShaderPassDesc& ShaderPassBase::Desc() const
    {
        return mImpl->desc;
    }
    void ShaderPassBase::SetEnabled(const bool on)
    {
        mImpl->enabled = on;
    }
    bool ShaderPassBase::Enabled() const
    {
        return mImpl->enabled;
    }

    ComputeQueryBase::ComputeQueryBase(
        ComputeQueryDesc desc, const std::size_t inputSize,
        const std::size_t outputSize, const std::size_t paramsSize) :
        mImpl(std::make_unique<Impl>())
    {
        mImpl->desc       = std::move(desc);
        mImpl->inputSize  = inputSize;
        mImpl->outputSize = outputSize;
        mImpl->paramsSize = paramsSize;
    }

    ComputeQueryBase::~ComputeQueryBase() = default;

    const ComputeQueryDesc& ComputeQueryBase::Desc() const
    {
        return mImpl->desc;
    }

    std::uint32_t ComputeQueryBase::LatencyFrames() const
    {
        return mImpl->latencyFrames;
    }

    float ComputeQueryBase::Latency() const
    {
        return static_cast<float>(mImpl->latencyFrames) * mImpl->frameSeconds;
    }

    bool ComputeQueryBase::RequestBytes(
        const void* inputs, const std::size_t count, const float time)
    {
        if (!inputs || count == 0 || count > mImpl->desc.capacity)
            return false;
        const auto* bytes = static_cast<const std::byte*>(inputs);
        mImpl->pending.assign(bytes, bytes + count * mImpl->inputSize);
        mImpl->pendingCount = count;
        mImpl->pendingTime  = time;
        return true;
    }

    namespace
    {
        std::string ShaderPath(skr::ServiceProvider& services,
                               const std::string&    relative)
        {
            const std::filesystem::path root =
                services.GetService<EngineOptions>()->shaderRoot;
            return (root / relative).generic_string();
        }

        std::size_t Index(const PassStage stage)
        {
            return static_cast<std::size_t>(stage);
        }

        void Transition(const vk::CommandBuffer cmd, const vk::Image image,
                        const vk::ImageAspectFlags aspect,
                        const vk::ImageLayout from, const vk::ImageLayout to)
        {
            const auto barrier =
                vk::ImageMemoryBarrier()
                    .setImage(image)
                    .setOldLayout(from)
                    .setNewLayout(to)
                    .setSrcAccessMask(vk::AccessFlagBits::eMemoryWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eMemoryRead |
                                      vk::AccessFlagBits::eMemoryWrite)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setSubresourceRange({ aspect, 0, 1, 0, 1 });
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                vk::PipelineStageFlagBits::eAllCommands, {},
                                nullptr, nullptr, barrier);
        }

        /// Copy @p source (in @p layout, left there) into @p copy, which ends
        /// in the same layout.
        void CopyImage(const vk::CommandBuffer cmd, Image& source, Image& copy,
                       const vk::ImageAspectFlags aspect,
                       const vk::ImageLayout layout, const vk::Extent2D extent)
        {
            using Layout = vk::ImageLayout;
            Transition(cmd, source.GetImage(), aspect, layout,
                       Layout::eTransferSrcOptimal);
            Transition(cmd, copy.GetImage(), aspect, Layout::eUndefined,
                       Layout::eTransferDstOptimal);
            const vk::ImageSubresourceLayers layers { aspect, 0, 0, 1 };
            const auto                       region =
                vk::ImageCopy()
                    .setSrcSubresource(layers)
                    .setDstSubresource(layers)
                    .setExtent({ extent.width, extent.height, 1 });
            cmd.copyImage(source.GetImage(), Layout::eTransferSrcOptimal,
                          copy.GetImage(), Layout::eTransferDstOptimal, region);
            Transition(cmd, source.GetImage(), aspect,
                       Layout::eTransferSrcOptimal, layout);
            Transition(cmd, copy.GetImage(), aspect,
                       Layout::eTransferDstOptimal, layout);
        }
    } // namespace

    ShaderPassHost::ShaderPassHost(
        const skr::Arc<Device>&               device,
        const skr::Arc<skr::ServiceProvider>& services,
        const std::uint32_t                   frameCount) :
        mDevice(device), mServices(services),
        mFrameCount(std::max(frameCount, 1u))
    {
        mSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eNearest)
                .setMinFilter(vk::Filter::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));
    }

    ShaderPassHost::~ShaderPassHost()
    {
        mDevice->WaitIdle();
        // Applications may still hold the objects: leave them inert.
        for (auto& pass : mPasses)
            destroyPipeline(*pass);
        for (auto& query : mQueries)
            destroyQuery(*query);
        destroyTargets(PassStage::AfterLighting);
        destroyTargets(PassStage::AfterTransparency);
        mDevice->Get().destroySampler(mSampler);
    }

    skr::Arc<Buffer> ShaderPassHost::makeBuffer(const int           usage,
                                                const std::uint64_t size) const
    {
        return BufferBuilder(mDevice)
            .SetUsage(static_cast<BufferUsage>(usage))
            .SetSize(std::max<std::uint64_t>(size, 16))
            .Build();
    }

    ShaderPassHost::FrameImages ShaderPassHost::imagesFor(
        const PassStage stage, const RenderFrameContext& ctx,
        const std::uint32_t frameIndex) const
    {
        FrameImages images;
        if (!ctx.deferred || !*ctx.deferred)
            return images;
        const auto& deferred = *ctx.deferred;
        images.depth         = deferred->GetDepthImage(frameIndex);
        if (stage == PassStage::AfterTransparency && ctx.translucent &&
            *ctx.translucent)
            images.color =
                (*ctx.translucent)->GetSceneWithTranslucency(frameIndex);
        if (!images.color)
            images.color = deferred->GetSceneColorImage(frameIndex);
        if (stage == PassStage::AfterLighting)
            images.velocity = deferred->GetVelocityImage(frameIndex);
        return images;
    }

    bool ShaderPassHost::ensureTargets(const PassStage    stage,
                                       const FrameImages& images)
    {
        if (!images.color || !images.depth ||
            (stage == PassStage::AfterLighting && !images.velocity))
            return false;

        auto& targets = mTargets[Index(stage)];
        if (targets.renderPass)
            return true;

        targets.colorFormat = images.color->GetFormat();
        targets.depthFormat = images.depth->GetFormat();
        targets.slots.resize(mFrameCount);

        const auto attachment =
            [](const vk::Format format, const vk::ImageLayout layout) {
                return vk::AttachmentDescription()
                    .setFormat(format)
                    .setSamples(vk::SampleCountFlagBits::e1)
                    .setLoadOp(vk::AttachmentLoadOp::eLoad)
                    .setStoreOp(vk::AttachmentStoreOp::eStore)
                    .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                    .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                    .setInitialLayout(layout)
                    .setFinalLayout(layout);
            };

        std::vector attachments {
            attachment(targets.colorFormat,
                       vk::ImageLayout::eShaderReadOnlyOptimal),
            attachment(targets.depthFormat,
                       vk::ImageLayout::eDepthStencilReadOnlyOptimal),
        };
        std::vector colorRefs { vk::AttachmentReference(
            0, vk::ImageLayout::eColorAttachmentOptimal) };
        if (images.velocity)
        {
            attachments.push_back(
                attachment(images.velocity->GetFormat(),
                           vk::ImageLayout::eShaderReadOnlyOptimal));
            colorRefs.emplace_back(2, vk::ImageLayout::eColorAttachmentOptimal);
        }
        const vk::AttachmentReference depthRef(
            1, vk::ImageLayout::eDepthStencilAttachmentOptimal);

        const auto subpass =
            vk::SubpassDescription()
                .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                .setColorAttachments(colorRefs)
                .setPDepthStencilAttachment(&depthRef);

        const auto allCommands = vk::PipelineStageFlagBits::eAllCommands;
        const auto allAccess =
            vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
        const std::array dependencies {
            vk::SubpassDependency(vk::SubpassExternal, 0, allCommands,
                                  allCommands, allAccess, allAccess),
            vk::SubpassDependency(0, vk::SubpassExternal, allCommands,
                                  allCommands, allAccess, allAccess),
        };

        targets.renderPass = mDevice->Get().createRenderPass(
            vk::RenderPassCreateInfo()
                .setAttachments(attachments)
                .setSubpasses(subpass)
                .setDependencies(dependencies));
        return true;
    }

    void ShaderPassHost::destroyTargets(const PassStage stage)
    {
        auto& targets = mTargets[Index(stage)];
        for (auto& slot : targets.slots)
            if (slot.framebuffer)
                mDevice->Get().destroyFramebuffer(slot.framebuffer);
        targets.slots.clear();
        if (targets.renderPass)
            mDevice->Get().destroyRenderPass(targets.renderPass);
        targets.renderPass = nullptr;
    }

    bool ShaderPassHost::createPipeline(ShaderPassBase& pass)
    {
        auto&       impl    = *pass.mImpl;
        const auto& desc    = impl.desc;
        const auto& targets = mTargets[Index(desc.stage)];
        auto&       device  = mDevice->Get();

        const bool fullscreen =
            std::holds_alternative<FullscreenGeometry>(desc.geometry);
        const auto vertexPath =
            desc.vertex.empty() && fullscreen
                ? std::string("DeferredCompressed/composing.vert.spv")
                : desc.vertex;

        const auto loader = mServices->GetService<ShaderModuleBuilder>();
        const auto vertex =
            loader->SetFilePath(ShaderPath(*mServices, vertexPath)).Build();
        const auto fragment =
            mServices->GetService<ShaderModuleBuilder>()
                ->SetFilePath(ShaderPath(*mServices, desc.fragment))
                .Build();

        const auto bothStages = vk::ShaderStageFlagBits::eVertex |
                                vk::ShaderStageFlagBits::eFragment;
        std::array<vk::DescriptorSetLayoutBinding, 4> bindings;
        for (std::uint32_t i = 0; i < bindings.size(); ++i)
            bindings[i] = vk::DescriptorSetLayoutBinding(
                i,
                i < 2 ? vk::DescriptorType::eUniformBuffer
                      : vk::DescriptorType::eCombinedImageSampler,
                1, bothStages);
        impl.setLayout = device.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        const auto bindless =
            mServices->GetService<MaterialDescriptorResources>();
        const std::array layouts { impl.setLayout,
                                   bindless->GetBindlessLayout() };
        impl.pipelineLayout = device.createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(layouts));

        const std::array poolSizes {
            vk::DescriptorPoolSize(
                vk::DescriptorType::eUniformBuffer, 2 * mFrameCount),
            vk::DescriptorPoolSize(
                vk::DescriptorType::eCombinedImageSampler, 2 * mFrameCount),
        };
        impl.pool = device.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                mFrameCount));
        const std::vector setLayouts(mFrameCount, impl.setLayout);
        impl.sets = device.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(impl.pool)
                .setSetLayouts(setLayouts));
        for (std::uint32_t i = 0; i < mFrameCount; ++i)
        {
            impl.frameBuffers.push_back(makeBuffer(
                static_cast<int>(BufferUsage::Uniform), sizeof(PassFrameData)));
            impl.paramBuffers.push_back(makeBuffer(
                static_cast<int>(BufferUsage::Uniform), impl.paramsSize));
        }

        const std::array stages {
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eVertex)
                .setModule(vertex->Get())
                .setPName("main"),
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eFragment)
                .setModule(fragment->Get())
                .setPName("main"),
        };
        const vk::PipelineVertexInputStateCreateInfo vertexInput;
        const auto                                   assembly =
            vk::PipelineInputAssemblyStateCreateInfo().setTopology(
                vk::PrimitiveTopology::eTriangleList);
        const auto viewport = vk::PipelineViewportStateCreateInfo()
                                  .setViewportCount(1)
                                  .setScissorCount(1);
        const auto raster =
            vk::PipelineRasterizationStateCreateInfo()
                .setPolygonMode(vk::PolygonMode::eFill)
                .setCullMode(vk::CullModeFlagBits::eNone)
                .setLineWidth(1.0f);
        const auto multisample =
            vk::PipelineMultisampleStateCreateInfo().setRasterizationSamples(
                vk::SampleCountFlagBits::e1);
        const std::array dynamics { vk::DynamicState::eViewport,
                                    vk::DynamicState::eScissor };
        const auto       dynamic =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(dynamics);

        const bool reverseZ =
            HasFlag(mServices->GetService<WindowOptions>()->renderFlags,
                    RenderFlags::ReverseZ);
        const auto depth =
            vk::PipelineDepthStencilStateCreateInfo()
                .setDepthTestEnable(desc.depth != PassDepth::None)
                .setDepthWriteEnable(desc.depth == PassDepth::TestWrite)
                .setDepthCompareOp(reverseZ ? vk::CompareOp::eGreaterOrEqual
                                            : vk::CompareOp::eLessOrEqual);

        using Component = vk::ColorComponentFlagBits;
        const auto rgba =
            Component::eR | Component::eG | Component::eB | Component::eA;
        auto colorState =
            vk::PipelineColorBlendAttachmentState().setColorWriteMask(rgba);
        if (desc.blend != PassBlend::Opaque)
        {
            const bool alpha = desc.blend == PassBlend::Alpha;
            colorState.setBlendEnable(true)
                .setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
                .setDstColorBlendFactor(
                    alpha ? vk::BlendFactor::eOneMinusSrcAlpha
                          : vk::BlendFactor::eOne)
                .setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
                .setDstAlphaBlendFactor(vk::BlendFactor::eOne);
        }
        std::vector blendStates { colorState };
        if (desc.stage == PassStage::AfterLighting)
        {
            auto velocity = vk::PipelineColorBlendAttachmentState();
            if (desc.writesVelocity)
                velocity.setColorWriteMask(Component::eR | Component::eG);
            blendStates.push_back(velocity);
        }
        const auto blend =
            vk::PipelineColorBlendStateCreateInfo().setAttachments(blendStates);

        impl.pipeline =
            device
                .createGraphicsPipeline(
                    mDevice->GetPipelineCache(),
                    vk::GraphicsPipelineCreateInfo()
                        .setStages(stages)
                        .setPVertexInputState(&vertexInput)
                        .setPInputAssemblyState(&assembly)
                        .setPViewportState(&viewport)
                        .setPRasterizationState(&raster)
                        .setPMultisampleState(&multisample)
                        .setPDepthStencilState(&depth)
                        .setPColorBlendState(&blend)
                        .setPDynamicState(&dynamic)
                        .setLayout(impl.pipelineLayout)
                        .setRenderPass(targets.renderPass))
                .value;

        device.destroyShaderModule(vertex->Get());
        device.destroyShaderModule(fragment->Get());
        return static_cast<bool>(impl.pipeline);
    }

    void ShaderPassHost::destroyPipeline(ShaderPassBase& pass)
    {
        auto& impl   = *pass.mImpl;
        auto& device = mDevice->Get();
        if (impl.pipeline)
            device.destroyPipeline(impl.pipeline);
        if (impl.pipelineLayout)
            device.destroyPipelineLayout(impl.pipelineLayout);
        if (impl.pool)
            device.destroyDescriptorPool(impl.pool);
        if (impl.setLayout)
            device.destroyDescriptorSetLayout(impl.setLayout);
        impl.pipeline       = nullptr;
        impl.pipelineLayout = nullptr;
        impl.pool           = nullptr;
        impl.setLayout      = nullptr;
        impl.sets.clear();
        impl.frameBuffers.clear();
        impl.paramBuffers.clear();
    }

    bool ShaderPassHost::Add(const skr::Arc<ShaderPassBase>& pass,
                             RenderFrameContext&             ctx)
    {
        if (!pass || std::ranges::find(mPasses, pass) != mPasses.end())
            return false;
        const auto& desc = pass->Desc();
        const bool  fullscreen =
            std::holds_alternative<FullscreenGeometry>(desc.geometry);
        const auto* grid = std::get_if<CameraGrid>(&desc.geometry);
        if (desc.fragment.empty() || (desc.vertex.empty() && !fullscreen) ||
            (desc.writesVelocity && desc.stage != PassStage::AfterLighting) ||
            (grid &&
             (grid->spacing <= 0.0f || grid->cells == 0 || grid->cells > 2048)))
            return false;

        if (!ensureTargets(desc.stage,
                           imagesFor(desc.stage, ctx, ctx.frameIndex)) ||
            !createPipeline(*pass))
            return false;
        mPasses.push_back(pass);
        return true;
    }

    void ShaderPassHost::Remove(const skr::Arc<ShaderPassBase>& pass)
    {
        const auto it = std::ranges::find(mPasses, pass);
        if (it == mPasses.end())
            return;
        mDevice->WaitIdle();
        destroyPipeline(**it);
        mPasses.erase(it);
    }

    void ShaderPassHost::Rebuild(const PassStage stage, RenderFrameContext& ctx)
    {
        for (auto& pass : mPasses)
            if (pass->Desc().stage == stage)
                destroyPipeline(*pass);
        destroyTargets(stage);
        for (auto& pass : mPasses)
            if (pass->Desc().stage == stage &&
                ensureTargets(stage, imagesFor(stage, ctx, ctx.frameIndex)))
                createPipeline(*pass);
    }

    void ShaderPassHost::Execute(const PassStage stage, RenderFrameContext& ctx)
    {
        if (!ctx.commandPool || !ctx.options ||
            IsDeferredDebugActive(ctx.options->deferredDebugView))
            return;
        const auto active = [stage](const skr::Arc<ShaderPassBase>& pass) {
            return pass->Enabled() && pass->Desc().stage == stage &&
                   pass->mImpl->pipeline;
        };
        if (std::ranges::none_of(mPasses, active))
            return;

        const auto images = imagesFor(stage, ctx, ctx.frameIndex);
        if (!ensureTargets(stage, images))
            return;

        auto&      targets = mTargets[Index(stage)];
        auto&      slot    = targets.slots[ctx.frameIndex % mFrameCount];
        const auto extent  = ctx.VkExtent();
        auto&      device  = mDevice->Get();
        const auto cmd     = ctx.commandPool->GetCommandBuffer();

        if (!slot.framebuffer || slot.color != images.color->GetImageView() ||
            slot.depth != images.depth->GetImageView())
        {
            if (slot.framebuffer)
                device.destroyFramebuffer(slot.framebuffer);
            slot.color = images.color->GetImageView();
            slot.depth = images.depth->GetImageView();
            std::vector views { slot.color, slot.depth };
            if (images.velocity)
                views.push_back(images.velocity->GetImageView());
            slot.framebuffer = device.createFramebuffer(
                vk::FramebufferCreateInfo()
                    .setRenderPass(targets.renderPass)
                    .setAttachments(views)
                    .setWidth(extent.width)
                    .setHeight(extent.height)
                    .setLayers(1));
            slot.copiesReady = false;
        }

        if (!slot.copiesReady)
        {
            const auto copy =
                [&](const ImageUsage usage, const vk::Format format) {
                    return mServices->GetService<ImageBuilder>()
                        ->SetUsage(usage)
                        .SetFormat(format)
                        .SetWidth(extent.width)
                        .SetHeight(extent.height)
                        .SetSamples(vk::SampleCountFlagBits::e1)
                        .Build();
                };
            slot.colorCopy =
                copy(ImageUsage::GBufferSceneColor, targets.colorFormat);
            slot.depthCopy   = copy(ImageUsage::Depth, targets.depthFormat);
            slot.copiesReady = true;
            // Bound even by passes that do not read them.
            Transition(cmd, slot.colorCopy->GetImage(),
                       vk::ImageAspectFlagBits::eColor,
                       vk::ImageLayout::eUndefined,
                       vk::ImageLayout::eShaderReadOnlyOptimal);
            Transition(cmd, slot.depthCopy->GetImage(),
                       vk::ImageAspectFlagBits::eDepth,
                       vk::ImageLayout::eUndefined,
                       vk::ImageLayout::eDepthStencilReadOnlyOptimal);
        }

        const auto bindless =
            mServices->GetService<MaterialDescriptorResources>();
        const auto index = ctx.frameIndex % mFrameCount;

        for (auto& pass : mPasses)
        {
            if (!active(pass))
                continue;
            auto&       impl = *pass->mImpl;
            const auto& desc = impl.desc;

            if (desc.readsScene)
            {
                CopyImage(cmd, *images.color, *slot.colorCopy,
                          vk::ImageAspectFlagBits::eColor,
                          vk::ImageLayout::eShaderReadOnlyOptimal, extent);
                CopyImage(cmd, *images.depth, *slot.depthCopy,
                          vk::ImageAspectFlagBits::eDepth,
                          vk::ImageLayout::eDepthStencilReadOnlyOptimal,
                          extent);
            }

            auto          data     = frame;
            std::uint32_t vertices = 3, instances = 1;
            if (const auto* grid = std::get_if<CameraGrid>(&desc.geometry))
            {
                data.gridSpacing = grid->spacing;
                data.gridExtent  = grid->extent;
                data.gridCells   = grid->cells;
                vertices         = grid->cells * grid->cells * 6;
            }
            else if (const auto* list =
                         std::get_if<VertexCount>(&desc.geometry))
            {
                vertices  = list->vertices;
                instances = list->instances;
            }
            impl.frameBuffers[index]->Copy(&data, sizeof(data));
            impl.paramBuffers[index]->Copy(pass->ParamsData(), impl.paramsSize);

            const vk::DescriptorBufferInfo frameInfo(
                impl.frameBuffers[index]->Get(), 0, sizeof(PassFrameData));
            const vk::DescriptorBufferInfo paramInfo(
                impl.paramBuffers[index]->Get(), 0, vk::WholeSize);
            const vk::DescriptorImageInfo colorInfo(
                mSampler, slot.colorCopy->GetImageView(),
                vk::ImageLayout::eShaderReadOnlyOptimal);
            const vk::DescriptorImageInfo depthInfo(
                mSampler, slot.depthCopy->GetImageView(),
                vk::ImageLayout::eDepthStencilReadOnlyOptimal);
            const auto set   = impl.sets[index];
            const auto write = [set](const std::uint32_t      binding,
                                     const vk::DescriptorType type) {
                return vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(binding)
                    .setDescriptorCount(1)
                    .setDescriptorType(type);
            };
            using Type = vk::DescriptorType;
            const std::array writes {
                write(0, Type::eUniformBuffer).setPBufferInfo(&frameInfo),
                write(1, Type::eUniformBuffer).setPBufferInfo(&paramInfo),
                write(2, Type::eCombinedImageSampler).setPImageInfo(&colorInfo),
                write(3, Type::eCombinedImageSampler).setPImageInfo(&depthInfo),
            };
            device.updateDescriptorSets(writes, nullptr);

            const vk::Rect2D area({ 0, 0 }, extent);
            cmd.beginRenderPass(vk::RenderPassBeginInfo()
                                    .setRenderPass(targets.renderPass)
                                    .setFramebuffer(slot.framebuffer)
                                    .setRenderArea(area),
                                vk::SubpassContents::eInline);
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, impl.pipeline);
            const std::array sets { set, bindless->GetBindlessSet() };
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,
                                   impl.pipelineLayout, 0, sets, nullptr);
            cmd.setViewport(
                0, vk::Viewport(0.0f, 0.0f, static_cast<float>(extent.width),
                                static_cast<float>(extent.height), 0.0f, 1.0f));
            cmd.setScissor(0, area);
            cmd.draw(vertices, instances, 0, 0);
            cmd.endRenderPass();
        }
    }

    bool ShaderPassHost::Add(const skr::Arc<ComputeQueryBase>& query)
    {
        if (!query || std::ranges::find(mQueries, query) != mQueries.end())
            return false;
        auto& impl = *query->mImpl;
        if (impl.desc.shader.empty() || impl.desc.capacity == 0)
            return false;

        auto&      device  = mDevice->Get();
        const auto compute = vk::ShaderStageFlagBits::eCompute;

        std::array<vk::DescriptorSetLayoutBinding, 4> bindings;
        for (std::uint32_t i = 0; i < bindings.size(); ++i)
            bindings[i] = vk::DescriptorSetLayoutBinding(
                i,
                i < 2 ? vk::DescriptorType::eUniformBuffer
                      : vk::DescriptorType::eStorageBuffer,
                1, compute);
        impl.setLayout = device.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));
        impl.pipelineLayout = device.createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(impl.setLayout));

        const std::array poolSizes {
            vk::DescriptorPoolSize(
                vk::DescriptorType::eUniformBuffer, 2 * mFrameCount),
            vk::DescriptorPoolSize(
                vk::DescriptorType::eStorageBuffer, 2 * mFrameCount),
        };
        impl.pool = device.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                mFrameCount));
        const std::vector layouts(mFrameCount, impl.setLayout);
        impl.sets = device.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(impl.pool)
                .setSetLayouts(layouts));

        const auto inputBytes  = impl.inputSize * impl.desc.capacity;
        const auto outputBytes = impl.outputSize * impl.desc.capacity;
        impl.slots.resize(mFrameCount);
        for (std::uint32_t i = 0; i < mFrameCount; ++i)
        {
            auto& slot = impl.slots[i];
            slot.frame = makeBuffer(
                static_cast<int>(BufferUsage::Uniform), sizeof(PassFrameData));
            slot.params = makeBuffer(
                static_cast<int>(BufferUsage::Uniform), impl.paramsSize);
            slot.input =
                makeBuffer(static_cast<int>(BufferUsage::Storage), inputBytes);
            slot.output =
                makeBuffer(static_cast<int>(BufferUsage::Storage), outputBytes);
            slot.readback = makeBuffer(
                static_cast<int>(BufferUsage::Readback), outputBytes);

            const std::array infos {
                vk::DescriptorBufferInfo(slot.frame->Get(), 0, vk::WholeSize),
                vk::DescriptorBufferInfo(slot.params->Get(), 0, vk::WholeSize),
                vk::DescriptorBufferInfo(slot.input->Get(), 0, vk::WholeSize),
                vk::DescriptorBufferInfo(slot.output->Get(), 0, vk::WholeSize),
            };
            std::array<vk::WriteDescriptorSet, 4> writes;
            for (std::uint32_t b = 0; b < writes.size(); ++b)
                writes[b] = vk::WriteDescriptorSet()
                                .setDstSet(impl.sets[i])
                                .setDstBinding(b)
                                .setDescriptorCount(1)
                                .setDescriptorType(bindings[b].descriptorType)
                                .setPBufferInfo(&infos[b]);
            device.updateDescriptorSets(writes, nullptr);
        }

        const auto shader =
            mServices->GetService<ShaderModuleBuilder>()
                ->SetFilePath(ShaderPath(*mServices, impl.desc.shader))
                .Build();
        impl.pipeline =
            device
                .createComputePipeline(
                    mDevice->GetPipelineCache(),
                    vk::ComputePipelineCreateInfo()
                        .setStage(vk::PipelineShaderStageCreateInfo()
                                      .setStage(compute)
                                      .setModule(shader->Get())
                                      .setPName("main"))
                        .setLayout(impl.pipelineLayout))
                .value;
        device.destroyShaderModule(shader->Get());

        impl.latencyFrames = mFrameCount;
        impl.frameSeconds  = mFrameSeconds;
        mQueries.push_back(query);
        return true;
    }

    void ShaderPassHost::destroyQuery(ComputeQueryBase& query)
    {
        auto& impl   = *query.mImpl;
        auto& device = mDevice->Get();
        if (impl.pipeline)
            device.destroyPipeline(impl.pipeline);
        if (impl.pipelineLayout)
            device.destroyPipelineLayout(impl.pipelineLayout);
        if (impl.pool)
            device.destroyDescriptorPool(impl.pool);
        if (impl.setLayout)
            device.destroyDescriptorSetLayout(impl.setLayout);
        impl.pipeline       = nullptr;
        impl.pipelineLayout = nullptr;
        impl.pool           = nullptr;
        impl.setLayout      = nullptr;
        impl.sets.clear();
        impl.slots.clear();
        impl.pendingCount = 0;
    }

    void ShaderPassHost::Remove(const skr::Arc<ComputeQueryBase>& query)
    {
        const auto it = std::ranges::find(mQueries, query);
        if (it == mQueries.end())
            return;
        mDevice->WaitIdle();
        destroyQuery(**it);
        mQueries.erase(it);
    }

    void ShaderPassHost::CollectQueries(const std::uint32_t frameIndex)
    {
        for (auto& query : mQueries)
        {
            auto& impl        = *query->mImpl;
            impl.frameSeconds = mFrameSeconds;
            auto& slot        = impl.slots[frameIndex % mFrameCount];
            if (slot.recorded && slot.submitted)
            {
                slot.readback->InvalidateForHostRead();
                query->OnResult(slot.inputs.data(), slot.readback->GetMapped(),
                                slot.count, slot.time);
            }
            // A recording that was never submitted is dropped.
            slot.recorded  = false;
            slot.submitted = false;
        }
    }

    void ShaderPassHost::RecordQueries(const vk::CommandBuffer cmd,
                                       const std::uint32_t     frameIndex,
                                       const PassFrameData&    frameData)
    {
        for (auto& query : mQueries)
        {
            auto& impl = *query->mImpl;
            if (impl.pendingCount == 0 || !impl.pipeline)
                continue;
            const auto index  = frameIndex % mFrameCount;
            auto&      slot   = impl.slots[index];
            slot.inputs       = impl.pending;
            slot.count        = impl.pendingCount;
            slot.time         = impl.pendingTime;
            slot.recorded     = true;
            slot.submitted    = false;
            impl.pendingCount = 0;

            auto data       = frameData;
            data.time       = slot.time;
            data.queryCount = static_cast<std::uint32_t>(slot.count);
            slot.frame->Copy(&data, sizeof(data));
            slot.params->Copy(query->ParamsData(), impl.paramsSize);
            slot.input->Copy(slot.inputs.data(), slot.inputs.size());

            cmd.bindPipeline(vk::PipelineBindPoint::eCompute, impl.pipeline);
            cmd.bindDescriptorSets(
                vk::PipelineBindPoint::eCompute, impl.pipelineLayout, 0,
                impl.sets[index], nullptr);
            cmd.dispatch((data.queryCount + 63) / 64, 1, 1);

            const vk::MemoryBarrier toCopy(vk::AccessFlagBits::eShaderWrite,
                                           vk::AccessFlagBits::eTransferRead);
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                vk::PipelineStageFlagBits::eTransfer, {},
                                toCopy, nullptr, nullptr);
            cmd.copyBuffer(slot.output->Get(), slot.readback->Get(),
                           vk::BufferCopy(0, 0, slot.count * impl.outputSize));
            const vk::MemoryBarrier toHost(vk::AccessFlagBits::eTransferWrite,
                                           vk::AccessFlagBits::eHostRead);
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                vk::PipelineStageFlagBits::eHost, {}, toHost,
                                nullptr, nullptr);
        }
    }

    void ShaderPassHost::Submitted(const std::uint32_t frameIndex)
    {
        for (auto& query : mQueries)
        {
            auto& slot     = query->mImpl->slots[frameIndex % mFrameCount];
            slot.submitted = slot.recorded;
        }
    }

} // namespace FREYA_NAMESPACE
