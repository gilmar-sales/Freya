#include "Freya/Core/UiModelPreview.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"
#include "Freya/Internal/SynchronizedState.hpp"

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Builders/BloomPassBuilder.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/CompositePassBuilder.hpp"
#include "Freya/Builders/DeferredCompressedPassBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/IndirectDrawSystemBuilder.hpp"
#include "Freya/Builders/RenderTargetBuilder.hpp"
#include "Freya/Builders/ShadowPassBuilder.hpp"
#include "Freya/Builders/SsaoPassBuilder.hpp"
#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/PostProcess.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Core/Passes/BloomPass.hpp"
#include "Freya/Core/Passes/CompositePass.hpp"
#include "Freya/Core/Passes/DeferredCompressedPass.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Passes/SsaoPass.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/RenderTarget.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"
#include "Freya/Internal/VulkanCompat.hpp"
#include "Freya/WindowOptions.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace FREYA_NAMESPACE
{
    namespace
    {
        void SetFullViewport(const skr::Arc<CommandPool>& commandPool,
                             const vk::Extent2D           extent)
        {
            const auto commandBuffer = commandPool->GetCommandBuffer();
            auto       viewport =
                vk::Viewport()
                    .setX(0)
                    .setY(0)
                    .setWidth(static_cast<float>(extent.width))
                    .setHeight(static_cast<float>(extent.height))
                    .setMinDepth(0.0f)
                    .setMaxDepth(1.0f);
            auto scissor = vk::Rect2D().setOffset({ 0, 0 }).setExtent(extent);
            commandBuffer.setViewport(0, 1, &viewport);
            commandBuffer.setScissor(0, 1, &scissor);
        }

        bool IsBgra(const vk::Format format)
        {
            return format == vk::Format::eB8G8R8A8Unorm ||
                   format == vk::Format::eB8G8R8A8Srgb ||
                   format == vk::Format::eB8G8R8A8Snorm ||
                   format == vk::Format::eB8G8R8A8Uint ||
                   format == vk::Format::eA8B8G8R8UnormPack32;
        }

        glm::mat4 MakePreviewProjection(const float fovRadians,
                                        const float aspect, const float nearP,
                                        const float farP, const bool reverseZ)
        {
            auto projection =
                reverseZ ? glm::perspective(fovRadians, aspect, farP, nearP)
                         : glm::perspective(fovRadians, aspect, nearP, farP);
            projection[1][1] *= -1.f;
            return projection;
        }

        glm::mat4 MakePreviewOrtho(const float height, const float aspect,
                                   const float nearP, const float farP,
                                   const bool reverseZ)
        {
            const float halfH = std::max(0.001f, height) * 0.5f;
            const float halfW = halfH * aspect;
            auto        projection =
                reverseZ
                    ? glm::ortho(-halfW, halfW, -halfH, halfH, farP, nearP)
                    : glm::ortho(-halfW, halfW, -halfH, halfH, nearP, farP);
            projection[1][1] *= -1.f;
            return projection;
        }

    } // namespace

    struct UiModelPreview::Impl
    {
        skr::Arc<skr::ServiceProvider> serviceProvider;
        TexturePool*                   texturePool = nullptr;

        skr::Arc<Device>         device;
        skr::Arc<Surface>        surface;
        skr::Arc<PhysicalDevice> physicalDevice;
        skr::Arc<WindowOptions>  options;
        skr::Arc<CommandPool>    commandPool;

        skr::Arc<RenderTarget>           renderTarget;
        skr::Arc<SwapChain>              swapChain;
        skr::Arc<LightService>           lights;
        skr::Arc<ShadowPass>             shadow;
        skr::Arc<DeferredCompressedPass> deferred;
        skr::Arc<CompositePass>          composite;
        skr::Arc<IndirectDrawSystem>     indirect;
        skr::Arc<SsaoPass>               ssao;
        skr::Arc<BloomPass>              bloom;
        skr::Arc<Image>                  ssaoFallback;
        skr::Arc<Image>                  bloomStub;
        std::vector<skr::Arc<Image>>     bloomResults;
        vk::Sampler                      bloomSampler {};
        vk::Sampler                      depthSampler {};

        struct OrbitState
        {
            UiModelPreviewOrbit orbit;
            bool                dragging = false;
        };
        SynchronizedState<OrbitState>         orbitState;
        SynchronizedState<UiModelPreviewLook> lookState;
        // Render-only copy, protected by renderMutex.
        UiModelPreviewLook look {};
        std::mutex         renderMutex;
        Scene              scene;
        // Render-only snapshot, protected by renderMutex. UI mutations only
        // touch orbitState; deferred/shadow stages share this frame's copy.
        UiModelPreviewOrbit orbit {};
        TextureHandle       liveTexture {};
        glm::uvec2          extent { 512, 512 };

        std::atomic<float> frameDt { 0.f };
        std::atomic<bool>  active { true };

        ProjectionUniformBuffer projection {};
        glm::mat4               prevViewProjection { 1.f };
        float                   cameraNear = 0.1f;

        bool useSsao() const
        {
            return look.ssao.value_or(
                HasFlag(options->renderFlags, RenderFlags::Ssao));
        }

        bool useBloom() const
        {
            return look.bloom.value_or(
                HasFlag(options->renderFlags, RenderFlags::Bloom));
        }

        glm::vec4 ambient() const
        {
            return glm::vec4(
                look.ambientColor.value_or(options->ambientColor),
                look.ambientIntensity.value_or(options->ambientIntensity));
        }

        struct PostEntry
        {
            skr::Arc<PostProcess> effect;
            bool                  built = false;
        };
        std::vector<PostEntry> postProcesses; // protected by renderMutex

        void runPostProcesses(const skr::Arc<CommandPool>& cmdPool,
                              const skr::Arc<SwapChain>&   sc,
                              const std::uint32_t          frameIndex)
        {
            if (postProcesses.empty())
                return;

            RenderFrameContext ctx;
            ctx.commandPool  = cmdPool;
            ctx.swapChain    = sc;
            ctx.options      = options;
            ctx.renderExtent = Extent2D { extent.x, extent.y };
            ctx.outputExtent = ctx.renderExtent;
            ctx.frameIndex   = frameIndex;
            ctx.cameraNear   = cameraNear;
            ctx.projection   = &projection;
            ctx.deferred     = &deferred;

            for (auto& entry : postProcesses)
            {
                if (!entry.effect || !entry.effect->Enabled())
                    continue;
                if (!entry.built)
                {
                    entry.effect->Rebuild(ctx, *serviceProvider);
                    entry.built = true;
                }
                entry.effect->Execute(ctx);
            }
        }

        void unregisterLive()
        {
            if (texturePool && liveTexture.IsValid())
            {
                texturePool->UnregisterExternal(liveTexture);
                liveTexture = {};
            }
        }

        void registerLive()
        {
            unregisterLive();
            if (!texturePool || !renderTarget)
                return;
            liveTexture = texturePool->RegisterExternalImage(
                reinterpret_cast<void*>(static_cast<VkImageView>(
                    renderTarget->GetColorImageView())),
                reinterpret_cast<void*>(
                    static_cast<VkSampler>(renderTarget->GetSampler())),
                renderTarget->GetExtent().width,
                renderTarget->GetExtent().height);
        }

        skr::Arc<Image> createWhite1x1() const
        {
            constexpr std::uint8_t kWhite[] = { 255, 255, 255, 255 };
            auto                   staging =
                BufferBuilder(device)
                    .SetUsage(BufferUsage::Staging)
                    .SetSize(sizeof(kWhite))
                    .SetData(const_cast<std::uint8_t*>(kWhite))
                    .Build();
            return serviceProvider->GetService<ImageBuilder>()
                ->SetUsage(ImageUsage::Texture)
                .SetFormat(vk::Format::eR8G8B8A8Unorm)
                .SetWidth(1)
                .SetHeight(1)
                .SetChannels(4)
                .SetStagingBuffer(staging)
                .SetData(const_cast<std::uint8_t*>(kWhite))
                .Build();
        }

        skr::Arc<Image> createBlack1x1() const
        {
            constexpr std::uint8_t kBlack[] = { 0, 0, 0, 0 };
            auto                   staging =
                BufferBuilder(device)
                    .SetUsage(BufferUsage::Staging)
                    .SetSize(sizeof(kBlack))
                    .SetData(const_cast<std::uint8_t*>(kBlack))
                    .Build();
            return serviceProvider->GetService<ImageBuilder>()
                ->SetUsage(ImageUsage::Texture)
                .SetFormat(vk::Format::eR8G8B8A8Unorm)
                .SetWidth(1)
                .SetHeight(1)
                .SetChannels(4)
                .SetStagingBuffer(staging)
                .SetData(const_cast<std::uint8_t*>(kBlack))
                .Build();
        }

        void destroyPasses()
        {
            if (device && bloomSampler)
            {
                device->Get().destroySampler(bloomSampler);
                bloomSampler = nullptr;
            }
            if (device && depthSampler)
            {
                device->Get().destroySampler(depthSampler);
                depthSampler = nullptr;
            }
            deferred.reset();
            shadow.reset();
            composite.reset();
            indirect.reset();
            ssao.reset();
            bloom.reset();
            bloomResults.clear();
            ssaoFallback.reset();
            bloomStub.reset();
            prevViewProjection = glm::mat4(1.f);
        }

        void destroyGpu()
        {
            unregisterLive();
            destroyPasses();
            renderTarget.reset();
            swapChain.reset();
        }

        void rebuildTarget(const glm::uvec2 newExtent)
        {
            extent = { std::max(1u, newExtent.x), std::max(1u, newExtent.y) };
            if (device)
                device->WaitIdle();

            unregisterLive();
            destroyPasses();
            renderTarget.reset();
            for (auto& entry : postProcesses)
                entry.built = false; // extent changed: rebuild lazily

            renderTarget = serviceProvider->GetService<RenderTargetBuilder>()
                               ->SetWidth(extent.x)
                               .SetHeight(extent.y)
                               .Build();

            if (!lights)
            {
                lights = skr::MakeArc<LightService>(serviceProvider);
                lights->AddLight(MakeDirectionalLight(
                    glm::normalize(glm::vec3(-0.35f, -1.f, -0.25f)),
                    glm::vec3(1.f, 0.97f, 0.92f), 2.5f));
            }

            projection.ambientLight = ambient();
            cameraNear              = orbit.nearPlane;
            registerLive();
        }

        void ensurePasses(const skr::Arc<SwapChain>& sc)
        {
            if (!sc || !renderTarget)
                return;
            // Keep passes across window resize (swapchain Arc changes).
            // Rebuild only when missing (first use / after preview Resize).
            if (deferred && composite && shadow && indirect)
            {
                swapChain = sc;
                ensurePostPasses();
                return;
            }

            if (device)
                device->WaitIdle();
            destroyPasses();
            swapChain = sc;

            auto bones = serviceProvider->GetService<BoneMatrixResources>();
            auto materials =
                serviceProvider->GetService<MaterialDescriptorResources>();
            auto ibl      = serviceProvider->GetService<IBLService>();
            auto meshPool = serviceProvider->GetService<MeshPool>();

            // A preview covers a small viewport: a small page pool is
            // plenty (16 MiB instead of the main view's budget).
            shadow = ShadowPassBuilder(device, physicalDevice, options,
                                       serviceProvider, bones, materials)
                         .SetVsmPhysicalPages(256)
                         .Build();

            deferred =
                DeferredCompressedPassBuilder(
                    device, physicalDevice, surface, options,
                    serviceProvider->GetService<EngineOptions>(),
                    serviceProvider, lights, ibl, shadow, materials, bones)
                    .Build(sc, vk::Extent2D { extent.x, extent.y });

            composite =
                serviceProvider->GetService<CompositePassBuilder>()->Build(sc);

            indirect =
                IndirectDrawSystemBuilder(
                    device, physicalDevice, commandPool, meshPool, materials,
                    options, serviceProvider->GetService<EngineOptions>(),
                    serviceProvider)
                    .Build();
            if (indirect)
                indirect->ResizeHiZ(vk::Extent2D { extent.x, extent.y });

            ssaoFallback = createWhite1x1();
            bloomStub    = createBlack1x1();
            bloomSampler = device->Get().createSampler(
                vk::SamplerCreateInfo()
                    .setMagFilter(vk::Filter::eLinear)
                    .setMinFilter(vk::Filter::eLinear)
                    .setMipmapMode(vk::SamplerMipmapMode::eLinear)
                    .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                    .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                    .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

            depthSampler = device->Get().createSampler(
                vk::SamplerCreateInfo()
                    .setMagFilter(vk::Filter::eNearest)
                    .setMinFilter(vk::Filter::eNearest)
                    .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                    .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                    .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                    .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));

            ensurePostPasses();
        }

        void ensurePostPasses()
        {
            if (!swapChain || !deferred || !options)
                return;

            const vk::Extent2D vkExtent { extent.x, extent.y };

            if (useSsao())
            {
                if (!ssao)
                    ssao =
                        serviceProvider->GetService<SsaoPassBuilder>()->Build(
                            swapChain, vkExtent);
            }
            else if (ssao)
            {
                device->WaitIdle(); // toggled at runtime: retire in-flight use
                ssao.reset();
            }

            if (useBloom())
            {
                if (!bloom)
                {
                    bloom =
                        serviceProvider->GetService<BloomPassBuilder>()->Build(
                            swapChain,
                            deferred->GetSceneColorImage(0),
                            vkExtent);
                    bloomResults.clear();
                    bloomResults.resize(options->frameCount);
                    for (std::uint32_t i = 0; i < options->frameCount; ++i)
                    {
                        bloomResults[i] =
                            serviceProvider->GetService<ImageBuilder>()
                                ->SetUsage(ImageUsage::Color)
                                .SetFormat(vk::Format::eR16G16B16A16Sfloat)
                                .SetWidth(extent.x)
                                .SetHeight(extent.y)
                                .SetSamples(vk::SampleCountFlagBits::e1)
                                .Build();
                    }
                }
            }
            else if (bloom)
            {
                device->WaitIdle();
                bloom.reset();
                bloomResults.clear();
            }
        }

        UiModelPreviewOrbit updateOrbit(const float dt)
        {
            return orbitState.WithLock([&](OrbitState& state) {
                auto& orbit = state.orbit;
                if (orbit.autoRotate && !state.dragging && orbit.enabled)
                    orbit.yawDeg += orbit.autoSpeed * dt;
                return orbit;
            });
        }

        void applyCamera(const UiModelPreviewOrbit& orbit)
        {
            const float yawRad   = glm::radians(orbit.yawDeg);
            const float pitchRad = glm::radians(orbit.pitchDeg);
            const float dist     = std::max(0.05f, orbit.distance);

            const glm::vec3 offset {
                dist * std::cos(pitchRad) * std::sin(yawRad),
                dist * std::sin(pitchRad),
                dist * std::cos(pitchRad) * std::cos(yawRad)
            };
            const glm::vec3 eye = orbit.target + offset;
            const glm::vec3 up  = glm::length(orbit.up) > 1e-4f
                                      ? glm::normalize(orbit.up)
                                      : glm::vec3 { 0.f, 1.f, 0.f };
            const float aspect = extent.y > 0 ? static_cast<float>(extent.x) /
                                                    static_cast<float>(extent.y)
                                              : 1.f;

            const bool reverseZ =
                HasFlag(options->renderFlags, RenderFlags::ReverseZ);

            projection.view =
                orbit.customView.value_or(glm::lookAt(eye, orbit.target, up));
            projection.projection = orbit.customProjection.value_or(
                orbit.orthographic
                    ? MakePreviewOrtho(orbit.orthoHeight, aspect,
                                       orbit.nearPlane, orbit.farPlane,
                                       reverseZ)
                    : MakePreviewProjection(
                          glm::radians(orbit.fovDegrees), aspect,
                          orbit.nearPlane, orbit.farPlane, reverseZ));
            projection.ambientLight       = ambient();
            projection.prevViewProjection = prevViewProjection;
            projection.invViewProjection =
                glm::inverse(projection.projection * projection.view);
            cameraNear = orbit.nearPlane;

            const glm::vec3 camPos =
                glm::vec3(glm::inverse(projection.view)[3]);
            const auto forward =
                -glm::normalize(glm::vec3(glm::transpose(projection.view)[2]));
            lights->Update(0, camPos, forward);
        }

        void blitBloomToFullRes(const skr::Arc<CommandPool>& cmdPool,
                                const std::uint32_t          frameIndex)
        {
            if (!bloom || frameIndex >= bloomResults.size() ||
                !bloomResults[frameIndex])
                return;

            auto bloomUp     = bloom->GetBloomUpImage(frameIndex);
            auto bloomResult = bloomResults[frameIndex];
            if (!bloomUp || !bloomResult)
                return;

            auto       commandBuffer = cmdPool->GetCommandBuffer();
            const auto vkExtent      = vk::Extent2D { extent.x, extent.y };
            const auto bloomExtent =
                ScaledExtent(vkExtent, options->bloomResolutionDivisor);
            const auto srcW = static_cast<std::int32_t>(bloomExtent.width);
            const auto srcH = static_cast<std::int32_t>(bloomExtent.height);

            const auto range =
                vk::ImageSubresourceRange()
                    .setAspectMask(vk::ImageAspectFlagBits::eColor)
                    .setBaseMipLevel(0)
                    .setLevelCount(1)
                    .setBaseArrayLayer(0)
                    .setLayerCount(1);

            auto srcBarrier =
                vk::ImageMemoryBarrier()
                    .setImage(bloomUp->GetImage())
                    .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                    .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                    .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
                    .setSubresourceRange(range);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eFragmentShader,
                vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr,
                srcBarrier);

            auto dstBarrier =
                vk::ImageMemoryBarrier()
                    .setImage(bloomResult->GetImage())
                    .setSrcAccessMask({})
                    .setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
                    .setOldLayout(vk::ImageLayout::eUndefined)
                    .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
                    .setSubresourceRange(range);
            commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                          vk::PipelineStageFlagBits::eTransfer,
                                          {}, nullptr, nullptr, dstBarrier);

            auto blit =
                vk::ImageBlit {}
                    .setSrcSubresource(
                        vk::ImageSubresourceLayers {}
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setMipLevel(0)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1))
                    .setDstSubresource(
                        vk::ImageSubresourceLayers {}
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setMipLevel(0)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1));
            blit.setSrcOffsets(
                { vk::Offset3D { 0, 0, 0 }, vk::Offset3D { srcW, srcH, 1 } });
            blit.setDstOffsets(
                { vk::Offset3D { 0, 0, 0 },
                  vk::Offset3D { static_cast<std::int32_t>(extent.x),
                                 static_cast<std::int32_t>(extent.y), 1 } });

            commandBuffer.blitImage(
                bloomUp->GetImage(), vk::ImageLayout::eTransferSrcOptimal,
                bloomResult->GetImage(), vk::ImageLayout::eTransferDstOptimal,
                1, &blit, vk::Filter::eLinear);

            srcBarrier.setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eTransfer,
                vk::PipelineStageFlagBits::eFragmentShader, {}, nullptr,
                nullptr, srcBarrier);

            dstBarrier.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eTransfer,
                vk::PipelineStageFlagBits::eFragmentShader, {}, nullptr,
                nullptr, dstBarrier);
        }

        void uploadScene(const std::uint32_t frameIndex)
        {
            if (!indirect)
                return;

            std::vector<SceneInstanceUpload> uploads;
            uploads.reserve(scene.Size());
            scene.ForEach([&](Scene::InstanceId, const Scene::Instance& inst) {
                uploads.push_back(SceneInstanceUpload {
                    .transform   = inst.transform,
                    .mesh        = inst.mesh,
                    .material    = inst.material,
                    .entityId    = inst.entityId,
                    .techniqueId = inst.techniqueId,
                    .flags       = inst.flags,
                    .boneOffset  = inst.boneOffset,
                    .boneCount   = inst.boneCount,
                });
            });

            if (uploads.empty())
            {
                indirect->CommitSceneFrame(frameIndex);
                return;
            }

            indirect->BeginSceneInstances();
            indirect->ReserveSceneInstances(
                static_cast<std::uint32_t>(uploads.size()));
            indirect->UploadSceneInstances(uploads);
            indirect->EndSceneInstances(frameIndex);
            indirect->SyncMeshInfo();
        }

        void clearOnly(const skr::Arc<CommandPool>& cmdPool)
        {
            if (!renderTarget || !composite)
                return;
            const auto clear =
                ToVkClearValue(glm::vec4(0.12f, 0.13f, 0.15f, 1.f));
            composite->Begin(renderTarget->GetRenderPass(),
                             renderTarget->GetFramebuffer(),
                             renderTarget->GetExtent(), cmdPool, clear);
            composite->End(cmdPool);
        }

        void recordDeferred(const skr::Arc<CommandPool>& cmdPool,
                            const skr::Arc<SwapChain>&   sc,
                            const std::uint32_t          frameIndex)
        {
            ensurePasses(sc);
            if (!deferred || !shadow || !indirect || !composite ||
                !renderTarget || !ssaoFallback || !bloomStub)
            {
                clearOnly(cmdPool);
                return;
            }

            const vk::Extent2D vkExtent { extent.x, extent.y };
            const glm::mat4 viewProj = projection.projection * projection.view;
            const glm::vec3 cameraPos =
                glm::vec3(glm::inverse(projection.view)[3]);
            const glm::vec3 cameraForward =
                -glm::normalize(glm::vec3(glm::transpose(projection.view)[2]));
            const bool reverseZ =
                HasFlag(options->renderFlags, RenderFlags::ReverseZ);

            deferred->UpdateProjection(projection, frameIndex);
            lights->Update(frameIndex, cameraPos, cameraForward);

            uploadScene(frameIndex);

            const std::uint32_t usedMask = indirect->UsedTechniqueMask();

            // Per-technique lists together are the opaque camera set: one
            // batch, and the depth prepass draws them (no all-technique
            // cull).
            std::array<CullRequest, kMaxMaterialTechniques> cameraRequests {};
            std::uint32_t cameraRequestCount = 0;
            for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
            {
                if ((usedMask & (1u << t)) == 0)
                    continue;
                cameraRequests[cameraRequestCount++] =
                    CullRequest { viewProj, CullMode::Camera, t };
            }
            indirect->SetCullView(cameraPos, vkExtent);
            indirect->DispatchCullBatch(
                std::span(cameraRequests.data(), cameraRequestCount),
                reverseZ);

            deferred->Begin(sc, cmdPool);
            SetFullViewport(cmdPool, vkExtent);

            auto currentSubpass = deferred->GetCurrentSubpass();
            if (currentSubpass == DefDepthPrePass)
            {
                for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
                {
                    if ((usedMask & (1u << t)) == 0)
                        continue;
                    indirect->ExecuteDraws(
                        true, deferred->GetVertexPipelineLayout(), t,
                        DrawCulling::BackfaceByMaterial);
                }
                deferred->NextSubpass(cmdPool);

                bool drew = false;
                for (std::uint32_t t = 0; t < kMaxMaterialTechniques; ++t)
                {
                    if ((usedMask & (1u << t)) == 0)
                        continue;
                    deferred->BindGBufferTechnique(t, cmdPool, frameIndex);
                    indirect->ExecuteDraws(
                        true, deferred->GetVertexPipelineLayout(), t,
                        DrawCulling::BackfaceByMaterial);
                    drew = true;
                }
                if (!drew)
                    deferred->BindGBufferTechnique(0, cmdPool, frameIndex);
            }
            deferred->End(cmdPool);

            indirect->BuildHiZ(deferred->GetDepthImage(frameIndex), reverseZ);

            if (ssao)
            {
                ssao->Dispatch(cmdPool, deferred->GetDepthImage(frameIndex),
                               deferred->GetNormalImage(frameIndex),
                               projection.view, projection.projection, reverseZ,
                               look.ssaoRadius.value_or(options->ssaoRadius),
                               look.ssaoBias.value_or(options->ssaoBias),
                               look.ssaoPower.value_or(options->ssaoPower),
                               look.ssaoIntensity.value_or(
                                   options->ssaoIntensity));
            }

            if (look.shadows.value_or(
                    HasFlag(options->renderFlags, RenderFlags::Shadows)) &&
                shadow->GetVirtualShadowMap())
            {
                shadow->Update(*lights, cameraPos);
                deferred->CullLights(cmdPool, frameIndex);
                const VirtualShadowMap::LightInputs lightInputs {
                    LightServiceGpu::LightDataInfo(*lights, frameIndex),
                    deferred->GetLightTileBuffer(),
                    deferred->GetLightTileCountX(),
                };
                shadow->GetVirtualShadowMap()->Render(
                    cmdPool, *indirect, deferred->GetDepthImage(frameIndex),
                    deferred->GetNormalImage(frameIndex), lightInputs,
                    projection.view, projection.projection, vkExtent, reverseZ,
                    frameIndex);
            }

            auto ssaoImage = ssao ? ssao->GetOutputImage() : ssaoFallback;
            auto maskImage = ssaoFallback;
            if (!ssaoImage)
                ssaoImage = ssaoFallback;
            if (!maskImage)
                maskImage = ssaoFallback;

            deferred->BeginLighting(cmdPool, ssaoImage, maskImage, frameIndex);
            SetFullViewport(cmdPool, vkExtent);
            deferred->DrawLighting(cmdPool, frameIndex, 0);
            deferred->EndLighting(cmdPool);

            runPostProcesses(cmdPool, sc, frameIndex);

            if (bloom)
            {
                bloom->SetThresholdInput(
                    frameIndex, deferred->GetSceneColorImage(frameIndex));
                const auto bloomExtent =
                    ScaledExtent(vkExtent, options->bloomResolutionDivisor);
                auto commandBuffer = cmdPool->GetCommandBuffer();
                auto bloomViewport =
                    vk::Viewport()
                        .setX(0)
                        .setY(0)
                        .setWidth(static_cast<float>(bloomExtent.width))
                        .setHeight(static_cast<float>(bloomExtent.height))
                        .setMinDepth(0.0f)
                        .setMaxDepth(1.0f);
                auto bloomScissor =
                    vk::Rect2D().setOffset({ 0, 0 }).setExtent(bloomExtent);
                commandBuffer.setViewport(0, 1, &bloomViewport);
                commandBuffer.setScissor(0, 1, &bloomScissor);

                bloom->Begin(cmdPool, frameIndex);
                bloom->DrawFullscreenTriangle(cmdPool);
                bloom->AdvanceSubpass(BloomDownsampleSubpass, cmdPool,
                                      frameIndex);
                bloom->DrawFullscreenTriangle(cmdPool);
                bloom->AdvanceSubpass(BloomUpsampleSubpass, cmdPool,
                                      frameIndex);
                bloom->DrawFullscreenTriangle(cmdPool);
                bloom->End(cmdPool);
                blitBloomToFullRes(cmdPool, frameIndex);
            }

            skr::Arc<Image> sceneColor =
                deferred->GetSceneColorImage(frameIndex);
            skr::Arc<Image> bloomColor = bloomStub;
            if (bloom && frameIndex < bloomResults.size() &&
                bloomResults[frameIndex])
                bloomColor = bloomResults[frameIndex];

            composite->UpdateDescriptorSet(
                frameIndex, sceneColor, bloomColor, bloomSampler,
                deferred->GetDepthImage(frameIndex), depthSampler);
            SetFullViewport(cmdPool, vkExtent);
            const glm::vec4 background =
                look.background.value_or(options->clearColor);
            composite->Begin(
                renderTarget->GetRenderPass(), renderTarget->GetFramebuffer(),
                renderTarget->GetExtent(), cmdPool,
                ToVkClearValue(background));
            composite->BindPipeline(cmdPool, frameIndex);
            // Scene coverage over the background: alpha 0 stays transparent.
            composite->DrawFullscreenTriangle(cmdPool, 1.0f, 0.f, &background,
                                              reverseZ);
            composite->End(cmdPool);

            prevViewProjection = projection.projection * projection.view;
        }
    };

    UiModelPreview::UiModelPreview(
        const skr::Arc<skr::ServiceProvider>& serviceProvider,
        TexturePool& texturePool, const glm::uvec2 extent) :
        mImpl(std::make_unique<Impl>())
    {
        mImpl->serviceProvider = serviceProvider;
        mImpl->texturePool     = &texturePool;
        mImpl->device          = serviceProvider->GetService<Device>();
        mImpl->surface         = serviceProvider->GetService<Surface>();
        mImpl->physicalDevice  = serviceProvider->GetService<PhysicalDevice>();
        mImpl->options         = serviceProvider->GetService<WindowOptions>();
        mImpl->commandPool     = serviceProvider->GetService<CommandPool>();
        mImpl->rebuildTarget(extent);
    }

    UiModelPreview::~UiModelPreview()
    {
        if (mImpl && mImpl->device)
            mImpl->device->WaitIdle();
        if (mImpl)
            mImpl->destroyGpu();
    }

    void UiModelPreview::Resize(const glm::uvec2 extent)
    {
        std::lock_guard lock(mImpl->renderMutex);
        if (extent.x == mImpl->extent.x && extent.y == mImpl->extent.y)
            return;
        const auto sc = mImpl->swapChain;
        mImpl->rebuildTarget(extent);
        if (sc)
            mImpl->ensurePasses(sc);
    }

    TextureHandle UiModelPreview::Texture() const
    {
        std::lock_guard lock(mImpl->renderMutex);
        return mImpl->liveTexture;
    }

    glm::uvec2 UiModelPreview::Extent() const
    {
        std::lock_guard lock(mImpl->renderMutex);
        return mImpl->extent;
    }

    UiModelPreviewOrbit UiModelPreview::Orbit() const
    {
        return mImpl->orbitState.Snapshot().orbit;
    }

    void UiModelPreview::SetOrbit(const UiModelPreviewOrbit& orbit)
    {
        mImpl->orbitState.WithLock([&](Impl::OrbitState& state) {
            state.orbit          = orbit;
            state.orbit.pitchDeg = orbit.ClampPitch(orbit.pitchDeg);
        });
    }

    UiModelPreviewLook UiModelPreview::Look() const
    {
        return mImpl->lookState.Snapshot();
    }

    void UiModelPreview::SetLook(const UiModelPreviewLook& look)
    {
        mImpl->lookState.WithLock([&](UiModelPreviewLook& state) {
            state = look;
        });
    }

    void UiModelPreview::AddPostProcess(skr::Arc<PostProcess> effect)
    {
        if (!effect)
            return;
        std::lock_guard lock(mImpl->renderMutex);
        mImpl->postProcesses.push_back({ std::move(effect), false });
    }

    bool UiModelPreview::RemovePostProcess(const skr::Arc<PostProcess>& effect)
    {
        std::lock_guard lock(mImpl->renderMutex);
        return std::erase_if(mImpl->postProcesses, [&](const auto& entry) {
                   return entry.effect == effect;
               }) > 0;
    }

    void UiModelPreview::ClearPostProcesses()
    {
        std::lock_guard lock(mImpl->renderMutex);
        mImpl->postProcesses.clear();
    }

    Scene& UiModelPreview::PreviewScene()
    {
        return mImpl->scene;
    }

    const Scene& UiModelPreview::PreviewScene() const
    {
        return mImpl->scene;
    }

    LightService& UiModelPreview::Lights()
    {
        return *mImpl->lights;
    }

    const LightService& UiModelPreview::Lights() const
    {
        return *mImpl->lights;
    }

    void UiModelPreview::FeedMouseMove(const float deltaX, const float deltaY)
    {
        mImpl->orbitState.WithLock([&](Impl::OrbitState& state) {
            auto& orbit = state.orbit;
            if (!orbit.enabled || !state.dragging)
                return;
            orbit.yawDeg += deltaX * orbit.sensitivity;
            orbit.pitchDeg =
                orbit.ClampPitch(orbit.pitchDeg - deltaY * orbit.sensitivity);
        });
    }

    void UiModelPreview::FeedMouseButton(const MouseButton button,
                                         const bool        down)
    {
        mImpl->orbitState.WithLock([&](Impl::OrbitState& state) {
            if (state.orbit.enabled && button == state.orbit.dragButton)
                state.dragging = down;
        });
    }

    void UiModelPreview::SetFrameDelta(const float dt)
    {
        mImpl->frameDt.store(dt, std::memory_order_relaxed);
    }

    void UiModelPreview::SetActive(const bool active)
    {
        // UI may hide a preview after Record but before frame submission.
        // waitIdle cannot retire resources in an unsubmitted command buffer;
        // keep the stack alive until resize/destruction on the coordinator.
        mImpl->active.store(active, std::memory_order_relaxed);
    }

    bool UiModelPreview::IsActive() const
    {
        return mImpl->active.load(std::memory_order_relaxed);
    }

    void UiModelPreview::Record(const skr::Arc<CommandPool>& commandPool,
                                const skr::Arc<SwapChain>&   swapChain,
                                const std::uint32_t          frameIndex)
    {
        std::lock_guard lock(mImpl->renderMutex);
        if (!mImpl->renderTarget)
            return;
        if (!mImpl->active.load(std::memory_order_relaxed))
            return;

        const float dt =
            mImpl->frameDt.exchange(0.f, std::memory_order_relaxed);
        mImpl->orbit = mImpl->updateOrbit(dt);
        mImpl->look  = mImpl->lookState.Snapshot();
        mImpl->ensurePostPasses();
        mImpl->applyCamera(mImpl->orbit);
        mImpl->recordDeferred(commandPool, swapChain, frameIndex);
    }

    TextureHandle UiModelPreview::CaptureSnapshot(TexturePool&     pool,
                                                  const glm::uvec2 size)
    {
        std::lock_guard lock(mImpl->renderMutex);
        if (!mImpl->renderTarget || !mImpl->device || !mImpl->commandPool)
            return {};

        const auto color = mImpl->renderTarget->GetColorImage();
        if (!color)
            return {};

        const auto srcW = mImpl->renderTarget->GetExtent().width;
        const auto srcH = mImpl->renderTarget->GetExtent().height;
        const auto fmt  = mImpl->renderTarget->GetFormat();
        const auto dstW = size.x > 0 ? size.x : srcW;
        const auto dstH = size.y > 0 ? size.y : srcH;

        mImpl->device->WaitIdle();

        const std::uint64_t byteSize =
            static_cast<std::uint64_t>(srcW) * srcH * 4u;
        auto staging = BufferBuilder(mImpl->device)
                           .SetUsage(BufferUsage::Readback)
                           .SetSize(byteSize)
                           .Build();

        auto cmd = mImpl->commandPool->CreateCommandBuffer();
        cmd.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

        const auto range =
            vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setBaseMipLevel(0)
                .setLevelCount(1)
                .setBaseArrayLayer(0)
                .setLayerCount(1);

        auto toSrc =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
                .setImage(color->GetImage())
                .setSubresourceRange(range);
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader,
                            vk::PipelineStageFlagBits::eTransfer, {}, nullptr,
                            nullptr, toSrc);

        const auto region =
            vk::BufferImageCopy()
                .setBufferOffset(0)
                .setImageSubresource(
                    vk::ImageSubresourceLayers()
                        .setAspectMask(vk::ImageAspectFlagBits::eColor)
                        .setMipLevel(0)
                        .setBaseArrayLayer(0)
                        .setLayerCount(1))
                .setImageExtent(vk::Extent3D { srcW, srcH, 1 });
        cmd.copyImageToBuffer(
            color->GetImage(), vk::ImageLayout::eTransferSrcOptimal,
            staging->Get(), 1, &region);

        auto toSample =
            vk::ImageMemoryBarrier()
                .setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(color->GetImage())
                .setSubresourceRange(range);
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                            vk::PipelineStageFlagBits::eFragmentShader, {},
                            nullptr, nullptr, toSample);

        cmd.end();

        vk::SubmitInfo submit;
        submit.setCommandBuffers(cmd);
        mImpl->device->SubmitAndWait(mImpl->device->GetGraphicsQueue(), submit);
        mImpl->commandPool->FreeCommandBuffer(cmd);

        const auto* src =
            static_cast<const std::uint8_t*>(staging->GetMapped());
        if (!src)
            return {};

        std::vector<std::uint8_t> rgba(
            static_cast<std::size_t>(srcW) * srcH * 4u);
        const bool bgra = IsBgra(fmt);
        for (std::uint32_t i = 0; i < srcW * srcH; ++i)
        {
            const auto* p = src + i * 4;
            if (bgra)
            {
                rgba[i * 4 + 0] = p[2];
                rgba[i * 4 + 1] = p[1];
                rgba[i * 4 + 2] = p[0];
                rgba[i * 4 + 3] = p[3];
            }
            else
            {
                std::memcpy(rgba.data() + i * 4, p, 4);
            }
        }

        if (dstW == srcW && dstH == srcH)
        {
            return pool.CreateTextureFromMemory(rgba.data(), srcW, srcH, 4, 1);
        }

        std::vector<std::uint8_t> scaled(
            static_cast<std::size_t>(dstW) * dstH * 4u);
        for (std::uint32_t y = 0; y < dstH; ++y)
        {
            const auto sy = y * srcH / dstH;
            for (std::uint32_t x = 0; x < dstW; ++x)
            {
                const auto sx  = x * srcW / dstW;
                const auto si  = (sy * srcW + sx) * 4u;
                const auto di  = (y * dstW + x) * 4u;
                scaled[di + 0] = rgba[si + 0];
                scaled[di + 1] = rgba[si + 1];
                scaled[di + 2] = rgba[si + 2];
                scaled[di + 3] = rgba[si + 3];
            }
        }
        return pool.CreateTextureFromMemory(scaled.data(), dstW, dstH, 4, 1);
    }

} // namespace FREYA_NAMESPACE
