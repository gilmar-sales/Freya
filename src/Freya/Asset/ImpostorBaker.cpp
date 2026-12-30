#include "Freya/Asset/ImpostorBaker.hpp"

#include "Freya/Asset/ImpostorProcessing.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/MeshPoolGpu.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Asset/Vertex.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/CommandPoolBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"
#include "Freya/EngineOptions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr auto kMapCount  = 3u;
        constexpr auto kMapFormat = vk::Format::eR8G8B8A8Unorm;

        struct BakePush
        {
            Mat4          mvp;
            Vec4          normalColumns[3];
            std::uint32_t materialId;
        };

        static_assert(sizeof(BakePush) <= 128,
                      "BakePush exceeds the guaranteed push constant size");

        struct DrawPart
        {
            Mesh              mesh;
            Mat4              transform;
            BakePush          push;
            vk::CullModeFlags cull;
        };

        /// Vulkan objects of one bake, destroyed on every exit path.
        struct BakeObjects
        {
            vk::Device         device;
            vk::RenderPass     renderPass;
            vk::Framebuffer    framebuffer;
            vk::PipelineLayout layout;
            vk::Pipeline       pipeline;

            ~BakeObjects()
            {
                if (pipeline)
                    device.destroyPipeline(pipeline);
                if (layout)
                    device.destroyPipelineLayout(layout);
                if (framebuffer)
                    device.destroyFramebuffer(framebuffer);
                if (renderPass)
                    device.destroyRenderPass(renderPass);
            }
        };

        vk::RenderPass CreateRenderPass(const vk::Device& device,
                                        const vk::Format  depthFormat)
        {
            std::array<vk::AttachmentDescription, kMapCount + 1> attachments;
            std::array<vk::AttachmentReference, kMapCount>       colorRefs;
            for (std::uint32_t i = 0; i < kMapCount; ++i)
            {
                attachments[i]
                    .setFormat(kMapFormat)
                    .setLoadOp(vk::AttachmentLoadOp::eClear)
                    .setStoreOp(vk::AttachmentStoreOp::eStore)
                    .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                    .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                    .setFinalLayout(vk::ImageLayout::eTransferSrcOptimal);
                colorRefs[i] = vk::AttachmentReference(
                    i, vk::ImageLayout::eColorAttachmentOptimal);
            }
            attachments[kMapCount]
                .setFormat(depthFormat)
                .setLoadOp(vk::AttachmentLoadOp::eClear)
                .setStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setStencilLoadOp(vk::AttachmentLoadOp::eDontCare)
                .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
                .setFinalLayout(
                    vk::ImageLayout::eDepthStencilAttachmentOptimal);

            const auto depthRef = vk::AttachmentReference(
                kMapCount, vk::ImageLayout::eDepthStencilAttachmentOptimal);
            const auto subpass =
                vk::SubpassDescription()
                    .setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
                    .setColorAttachments(colorRefs)
                    .setPDepthStencilAttachment(&depthRef);
            const auto toCopy =
                vk::SubpassDependency()
                    .setSrcSubpass(0)
                    .setDstSubpass(vk::SubpassExternal)
                    .setSrcStageMask(
                        vk::PipelineStageFlagBits::eColorAttachmentOutput)
                    .setDstStageMask(vk::PipelineStageFlagBits::eTransfer)
                    .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eTransferRead);

            return device.createRenderPass(
                vk::RenderPassCreateInfo()
                    .setAttachments(attachments)
                    .setSubpasses(subpass)
                    .setDependencies(toCopy));
        }

        vk::Pipeline CreatePipeline(
            const skr::Arc<Device>&               device,
            const skr::Arc<skr::ServiceProvider>& services,
            const vk::PipelineLayout layout, const vk::RenderPass renderPass)
        {
            const auto shaderRoot =
                services->GetService<EngineOptions>()->shaderRoot;
            const auto load = [&](const char* name) {
                return services->GetService<ShaderModuleBuilder>()
                    ->SetFilePath(shaderRoot + name)
                    .Build();
            };
            const auto vertex   = load("/Impostor/bake.vert.spv");
            const auto fragment = load("/Impostor/bake.frag.spv");

            const std::array stages = {
                vk::PipelineShaderStageCreateInfo()
                    .setStage(vk::ShaderStageFlagBits::eVertex)
                    .setModule(vertex->Get())
                    .setPName("main"),
                vk::PipelineShaderStageCreateInfo()
                    .setStage(vk::ShaderStageFlagBits::eFragment)
                    .setModule(fragment->Get())
                    .setPName("main"),
            };

            const auto binding = vk::VertexInputBindingDescription(
                0, sizeof(Vertex), vk::VertexInputRate::eVertex);
            const std::array attributes = {
                vk::VertexInputAttributeDescription(
                    0, 0, vk::Format::eR32G32B32Sfloat,
                    offsetof(Vertex, position)),
                vk::VertexInputAttributeDescription(
                    1, 0, vk::Format::eR32G32B32Sfloat,
                    offsetof(Vertex, color)),
                vk::VertexInputAttributeDescription(
                    2, 0, vk::Format::eR32G32B32Sfloat,
                    offsetof(Vertex, normal)),
                vk::VertexInputAttributeDescription(
                    3, 0, vk::Format::eR32G32B32A32Sfloat,
                    offsetof(Vertex, tangent)),
                vk::VertexInputAttributeDescription(
                    4, 0, vk::Format::eR32G32Sfloat,
                    offsetof(Vertex, texCoord)),
            };
            const auto vertexInput =
                vk::PipelineVertexInputStateCreateInfo()
                    .setVertexBindingDescriptions(binding)
                    .setVertexAttributeDescriptions(attributes);
            const auto inputAssembly =
                vk::PipelineInputAssemblyStateCreateInfo().setTopology(
                    vk::PrimitiveTopology::eTriangleList);
            const auto viewport = vk::PipelineViewportStateCreateInfo()
                                      .setViewportCount(1)
                                      .setScissorCount(1);
            const auto raster =
                vk::PipelineRasterizationStateCreateInfo()
                    .setPolygonMode(vk::PolygonMode::eFill)
                    .setFrontFace(vk::FrontFace::eCounterClockwise)
                    .setLineWidth(1.0f);
            const auto multisample =
                vk::PipelineMultisampleStateCreateInfo()
                    .setRasterizationSamples(vk::SampleCountFlagBits::e1);
            const auto depth =
                vk::PipelineDepthStencilStateCreateInfo()
                    .setDepthTestEnable(true)
                    .setDepthWriteEnable(true)
                    .setDepthCompareOp(vk::CompareOp::eLess);
            std::array<vk::PipelineColorBlendAttachmentState, kMapCount> blends;
            for (auto& blend : blends)
            {
                blend.setColorWriteMask(vk::ColorComponentFlagBits::eR |
                                        vk::ColorComponentFlagBits::eG |
                                        vk::ColorComponentFlagBits::eB |
                                        vk::ColorComponentFlagBits::eA);
            }
            const auto blend =
                vk::PipelineColorBlendStateCreateInfo().setAttachments(blends);
            const std::array dynamicStates = { vk::DynamicState::eViewport,
                                               vk::DynamicState::eScissor,
                                               vk::DynamicState::eCullMode };
            const auto       dynamic =
                vk::PipelineDynamicStateCreateInfo().setDynamicStates(
                    dynamicStates);

            const auto pipeline =
                device->Get()
                    .createGraphicsPipeline(
                        device->GetPipelineCache(),
                        vk::GraphicsPipelineCreateInfo()
                            .setStages(stages)
                            .setPVertexInputState(&vertexInput)
                            .setPInputAssemblyState(&inputAssembly)
                            .setPViewportState(&viewport)
                            .setPRasterizationState(&raster)
                            .setPMultisampleState(&multisample)
                            .setPDepthStencilState(&depth)
                            .setPColorBlendState(&blend)
                            .setPDynamicState(&dynamic)
                            .setLayout(layout)
                            .setRenderPass(renderPass))
                    .value;

            device->Get().destroyShaderModule(vertex->Get());
            device->Get().destroyShaderModule(fragment->Get());
            return pipeline;
        }

        /// Sphere around the transformed bounds of every part.
        void BoundingSphere(const std::span<const DrawPart> parts, Vec3& center,
                            float& radius)
        {
            Vec3 lo(std::numeric_limits<float>::max());
            Vec3 hi(std::numeric_limits<float>::lowest());
            for (const auto& part : parts)
            {
                for (std::uint32_t c = 0; c < 8; ++c)
                {
                    const Vec3 corner(
                        (c & 1u) ? part.mesh.aabbMax.x : part.mesh.aabbMin.x,
                        (c & 2u) ? part.mesh.aabbMax.y : part.mesh.aabbMin.y,
                        (c & 4u) ? part.mesh.aabbMax.z : part.mesh.aabbMin.z);
                    const Vec3 p = Vec3(part.transform * Vec4(corner, 1.0f));
                    lo           = Min(lo, p);
                    hi           = Max(hi, p);
                }
            }
            center = (lo + hi) * 0.5f;
            radius = Length(hi - lo) * 0.5f;
        }

        std::optional<TextureHandle> Upload(
            TexturePool& pool, const ImpostorAtlas& atlas,
            const std::vector<std::vector<std::uint8_t>>& levels)
        {
            const auto size    = atlas.gridSize * atlas.frameSize;
            const auto texture = pool.CreateTexture(
                TextureFormat::Rgba8Unorm, size, size, atlas.mipLevels);
            if (!texture)
                return std::nullopt;
            for (std::uint32_t level = 0; level < atlas.mipLevels; ++level)
            {
                if (!pool.UploadMip(*texture, level, levels[level].data(),
                                    levels[level].size()))
                {
                    pool.Destroy(*texture);
                    return std::nullopt;
                }
            }
            return texture;
        }
    } // namespace

    ImpostorBaker::ImpostorBaker(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mServiceProvider(serviceProvider)
    {
    }

    std::optional<ImpostorBakeResult> ImpostorBaker::Bake(
        const std::span<const ImpostorBakePart> parts,
        const ImpostorBakeOptions&              options)
    {
        const auto logger =
            mServiceProvider->GetService<skr::Logger<ImpostorBaker>>();
        const auto device = mServiceProvider->GetService<Device>();
        const auto physicalDevice =
            mServiceProvider->GetService<PhysicalDevice>();
        const auto meshPool     = mServiceProvider->GetService<MeshPool>();
        const auto materialPool = mServiceProvider->GetService<MaterialPool>();
        const auto texturePool  = mServiceProvider->GetService<TexturePool>();
        const auto materials =
            mServiceProvider->GetService<MaterialDescriptorResources>();

        if (parts.empty() || options.gridSize < 2 || options.gridSize > 32 ||
            options.frameSize < 8 || options.frameSize > 1024 ||
            !std::has_single_bit(options.frameSize) ||
            options.supersample < 1 || options.supersample > 4)
        {
            logger->LogWarning("ImpostorBaker: invalid options or no parts");
            return std::nullopt;
        }

        const auto atlasSize  = options.gridSize * options.frameSize;
        const auto renderSize = atlasSize * options.supersample;
        const auto limit =
            physicalDevice->Get().getProperties().limits.maxImageDimension2D;
        // Host memory: the readback holds three renderSize^2 images.
        if (renderSize > std::min(limit, 8192u))
        {
            logger->LogWarning("ImpostorBaker: render size {} is too large; "
                               "lower gridSize, frameSize or supersample",
                               renderSize);
            return std::nullopt;
        }

        std::vector<DrawPart> draws;
        draws.reserve(parts.size());
        for (const auto& part : parts)
        {
            if (!meshPool->Contains(part.mesh) ||
                !materialPool->Contains(part.material))
            {
                logger->LogWarning("ImpostorBaker: stale mesh or material");
                return std::nullopt;
            }
            const Mat4 normal = Transpose(Inverse(part.transform));
            draws.push_back(DrawPart {
                .mesh      = meshPool->GetMesh(part.mesh),
                .transform = part.transform,
                .push = { .mvp           = Mat4(1.0f),
                          .normalColumns = { normal[0], normal[1], normal[2] },
                          .materialId    = part.material.Index() },
                .cull = materials->IsDoubleSided(part.material.Index())
                            ? vk::CullModeFlagBits::eNone
                            : vk::CullModeFlagBits::eBack,
            });
        }

        ImpostorAtlas atlas {
            .mode      = options.mode,
            .gridSize  = options.gridSize,
            .frameSize = options.frameSize,
            .mipLevels = ImpostorMipCount(options.frameSize),
        };
        BoundingSphere(draws, atlas.center, atlas.radius);
        if (!(atlas.radius > 0.0f))
        {
            logger->LogWarning("ImpostorBaker: the parts have no volume");
            return std::nullopt;
        }
        atlas.frameHalfExtent =
            atlas.radius * static_cast<float>(options.frameSize) /
            static_cast<float>(options.frameSize - 2);

        const auto images = mServiceProvider->GetService<ImageBuilder>();
        const auto depthFormat =
            physicalDevice->GetDepthFormat(DepthPrecision::High);
        std::array<skr::Arc<Image>, kMapCount + 1> targets;
        for (std::uint32_t i = 0; i <= kMapCount; ++i)
        {
            const bool isDepth = i == kMapCount;
            targets[i] =
                images
                    ->SetUsage(isDepth ? ImageUsage::Depth : ImageUsage::Color)
                    .SetFormat(isDepth ? depthFormat : kMapFormat)
                    .SetWidth(renderSize)
                    .SetHeight(renderSize)
                    .SetSamples(vk::SampleCountFlagBits::e1)
                    .Build();
        }

        BakeObjects objects { .device = device->Get() };
        objects.renderPass = CreateRenderPass(device->Get(), depthFormat);

        std::array<vk::ImageView, kMapCount + 1> views;
        for (std::uint32_t i = 0; i <= kMapCount; ++i)
            views[i] = targets[i]->GetImageView();
        objects.framebuffer = device->Get().createFramebuffer(
            vk::FramebufferCreateInfo()
                .setRenderPass(objects.renderPass)
                .setAttachments(views)
                .setWidth(renderSize)
                .setHeight(renderSize)
                .setLayers(1));

        const auto pushRange = vk::PushConstantRange(
            vk::ShaderStageFlagBits::eVertex |
                vk::ShaderStageFlagBits::eFragment,
            0, sizeof(BakePush));
        objects.layout = device->Get().createPipelineLayout(
            vk::PipelineLayoutCreateInfo()
                .setSetLayouts(materials->GetBindlessLayout())
                .setPushConstantRanges(pushRange));
        objects.pipeline = CreatePipeline(
            device, mServiceProvider, objects.layout, objects.renderPass);

        const auto mapBytes =
            static_cast<std::uint64_t>(renderSize) * renderSize * 4;
        std::array<skr::Arc<Buffer>, kMapCount> readback;
        for (auto& buffer : readback)
        {
            buffer = BufferBuilder(device)
                         .SetUsage(BufferUsage::Readback)
                         .SetSize(mapBytes)
                         .Build();
        }

        const auto commandPool =
            mServiceProvider->GetService<CommandPoolBuilder>()
                ->SetCount(1)
                .Build();
        auto cmd = commandPool->GetCommandBuffer();
        cmd.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

        const auto clear =
            [](const float r, const float g, const float b, const float a) {
                return vk::ClearValue().setColor(
                    vk::ClearColorValue().setFloat32({ r, g, b, a }));
            };
        const std::array clears = {
            clear(0.0f, 0.0f, 0.0f, 0.0f),
            clear(0.5f, 0.5f, 0.5f, 1.0f),
            clear(1.0f, 0.0f, 1.0f, 1.0f),
            vk::ClearValue().setDepthStencil({ 1.0f, 0 }),
        };
        cmd.beginRenderPass(
            vk::RenderPassBeginInfo()
                .setRenderPass(objects.renderPass)
                .setFramebuffer(objects.framebuffer)
                .setRenderArea({ { 0, 0 }, { renderSize, renderSize } })
                .setClearValues(clears),
            vk::SubpassContents::eInline);
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, objects.pipeline);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, objects.layout,
                               0, materials->GetBindlessSet(), {});
        MeshPoolGpuAccess::BindGeometry(*meshPool, cmd);

        const float half = atlas.frameHalfExtent;
        const float r    = atlas.radius;
        // Depth 0..1 spans the bounding sphere exactly.
        Mat4 projection = Ortho(-half, half, -half, half, r, 3.0f * r);
        projection[1][1] *= -1.0f;

        const auto frameTexels = options.frameSize * options.supersample;
        for (std::uint32_t row = 0; row < options.gridSize; ++row)
        {
            for (std::uint32_t column = 0; column < options.gridSize; ++column)
            {
                const Vec3 direction = ImpostorFrameDirection(
                    column, row, options.gridSize, options.mode);
                const Mat4 view =
                    LookAt(atlas.center + direction * (2.0f * r), atlas.center,
                           ImpostorFrameBasis(direction).up);
                const Mat4 viewProj = projection * view;

                const auto x = column * frameTexels;
                const auto y = row * frameTexels;
                cmd.setViewport(
                    0,
                    vk::Viewport(static_cast<float>(x), static_cast<float>(y),
                                 static_cast<float>(frameTexels),
                                 static_cast<float>(frameTexels), 0.0f, 1.0f));
                cmd.setScissor(0, vk::Rect2D({ static_cast<std::int32_t>(x),
                                               static_cast<std::int32_t>(y) },
                                             { frameTexels, frameTexels }));

                for (auto& draw : draws)
                {
                    draw.push.mvp = viewProj * draw.transform;
                    cmd.setCullMode(draw.cull);
                    cmd.pushConstants(objects.layout,
                                      vk::ShaderStageFlagBits::eVertex |
                                          vk::ShaderStageFlagBits::eFragment,
                                      0, sizeof(BakePush), &draw.push);
                    cmd.drawIndexed(draw.mesh.indexCount, 1,
                                    draw.mesh.firstIndex,
                                    draw.mesh.vertexOffset, 0);
                }
            }
        }
        cmd.endRenderPass();

        const auto region =
            vk::BufferImageCopy()
                .setImageSubresource(
                    { vk::ImageAspectFlagBits::eColor, 0, 0, 1 })
                .setImageExtent({ renderSize, renderSize, 1 });
        for (std::uint32_t i = 0; i < kMapCount; ++i)
        {
            cmd.copyImageToBuffer(
                targets[i]->GetImage(), vk::ImageLayout::eTransferSrcOptimal,
                readback[i]->Get(), region);
        }
        const auto toHost =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eHostRead);
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                            vk::PipelineStageFlagBits::eHost, {}, toHost,
                            nullptr, nullptr);
        cmd.end();

        device->SubmitAndWait(device->GetGraphicsQueue(),
                              vk::SubmitInfo().setCommandBuffers(cmd));

        std::array<std::span<const std::uint8_t>, kMapCount> maps;
        for (std::uint32_t i = 0; i < kMapCount; ++i)
        {
            readback[i]->InvalidateForHostRead();
            maps[i] = { static_cast<const std::uint8_t*>(
                            readback[i]->GetMapped()),
                        mapBytes };
        }
        auto pixels =
            ProcessImpostorAtlas(maps[0], maps[1], maps[2], options.gridSize,
                                 options.frameSize, options.supersample);

        const auto albedo = Upload(*texturePool, atlas, pixels.albedo);
        const auto normalDepth =
            Upload(*texturePool, atlas, pixels.normalDepth);
        const auto material = Upload(*texturePool, atlas, pixels.material);
        if (!albedo || !normalDepth || !material)
        {
            for (const auto& texture : { albedo, normalDepth, material })
            {
                if (texture)
                    texturePool->Destroy(*texture);
            }
            logger->LogWarning("ImpostorBaker: atlas upload failed");
            return std::nullopt;
        }
        atlas.albedo      = *albedo;
        atlas.normalDepth = *normalDepth;
        atlas.material    = *material;

        ImpostorBakeResult result { .atlas = atlas };
        if (options.keepPixels)
            result.pixels = std::move(pixels);
        return result;
    }

} // namespace FREYA_NAMESPACE
