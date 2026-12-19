#include "Freya/Core/Passes/VirtualShadowMap.hpp"
#include "Freya/EngineOptions.hpp"

#include "Freya/Asset/InstanceTransform.hpp"
#include "Freya/Asset/Vertex.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/CommandPoolBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/Vulkan/DebugLabels.hpp"
#include "Freya/Core/Vulkan/ShaderModule.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"
#include "Freya/Internal/VertexInput.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>

namespace FREYA_NAMESPACE
{
    namespace
    {
        enum VsmMode : std::uint32_t
        {
            kModeBegin      = 0,
            kModeMark       = 1,
            kModeUpdate     = 2,
            kModeInvalidate = 3,
            kModeAlloc      = 4,
            kModeFinalize   = 5,
            kModeClear      = 6,
            kModeCull       = 7,
        };

        /// Matches the VsmState block in vsm.comp.
        struct VsmState
        {
            std::int32_t  freeTop;
            std::uint32_t allocCount;
            std::uint32_t dirtyCount;
            std::uint32_t drawCount;
            std::uint32_t allocFail;
            std::uint32_t pad[3];
            glm::ivec4    dirtyRect[kVsmMaxLevels];
        };
        constexpr vk::DeviceSize kDrawCountOffset =
            offsetof(VsmState, drawCount);

        constexpr std::uint32_t kGroupSize = 64;

        std::uint32_t Groups(const std::uint32_t count)
        {
            return (count + kGroupSize - 1) / kGroupSize;
        }

        void ComputeBarrier(const vk::CommandBuffer cb)
        {
            const auto barrier =
                vk::MemoryBarrier()
                    .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                      vk::AccessFlagBits::eShaderWrite);
            cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                               vk::PipelineStageFlagBits::eComputeShader, {},
                               barrier, {}, {});
        }

        glm::vec3 UpFor(const glm::vec3& dir)
        {
            return std::abs(dir.y) < 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f)
                                           : glm::vec3(1.0f, 0.0f, 0.0f);
        }

        glm::mat4 LightViewFor(const glm::vec3& dir)
        {
            return glm::lookAt(glm::vec3(0.0f), dir, UpFor(dir));
        }

        /// Cube face axes, in the order VsmLocalView picks them.
        constexpr std::array<glm::vec3, 6> kCubeFaces {
            glm::vec3(1, 0, 0),  glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0),
            glm::vec3(0, -1, 0), glm::vec3(0, 0, 1),  glm::vec3(0, 0, -1),
        };

        /// Faces overlap a little so the 4x4 filter near a cube edge still
        /// finds its texels inside the face it picked.
        constexpr float kPointFaceTanHalf = 1.05f;

        std::uint32_t LocalMipEntryOffset(const std::uint32_t mip)
        {
            std::uint32_t offset = 0;
            for (std::uint32_t m = 0; m < mip; ++m)
            {
                const auto pages = kVsmLocalPagesPerAxis >> m;
                offset += pages * pages;
            }
            return offset;
        }

        constexpr vk::DeviceSize kLevelsStride =
            sizeof(VsmLevelGpu) * kVsmMaxLevels;
        constexpr vk::DeviceSize kLightViewsStride =
            sizeof(std::uint32_t) * kMaxLights;
        static_assert(kLevelsStride % 256 == 0);
        static_assert(kLightViewsStride % 256 == 0);
    } // namespace

    VirtualShadowMap::VirtualShadowMap(
        const skr::Arc<Device>&                      device,
        const skr::Arc<WindowOptions>&               options,
        const skr::Arc<skr::ServiceProvider>&        serviceProvider,
        const skr::Arc<BoneMatrixResources>&         boneResources,
        const skr::Arc<MaterialDescriptorResources>& materials,
        const std::uint32_t                          physicalPages) :
        mDevice(device), mOptions(options), mBones(boneResources),
        mMaterials(materials), mFrameCount(std::max(1u, options->frameCount)),
        mMaxDraws(131072)
    {
        mLightViews.assign(kMaxLights, kVsmNoView);
        createBuffers();
        // Lighting may read the uniforms before the first Render (or with
        // shadows off): start disabled.
        const VsmUniformBuffer         disabled {};
        const std::vector<VsmLevelGpu> noLevels(kVsmMaxLevels);
        for (std::uint32_t frame = 0; frame < mFrameCount; ++frame)
        {
            mUniforms->Copy(&disabled, sizeof(disabled),
                            vk::DeviceSize { frame } * sizeof(disabled));
            mLevels->Copy(noLevels.data(), kLevelsStride,
                          frame * kLevelsStride);
            mLightViewTable->Copy(mLightViews.data(), kLightViewsStride,
                                  frame * kLightViewsStride);
        }
        mSettings = GetVsmSettings(*mOptions);
        createPool(physicalPages);
        mSettings.physicalPages = mPoolPages;
        mFramePools.assign(mFrameCount, mPool);
        mPendingStats.resize(mFrameCount);
        initPoolLayout(*serviceProvider);
        createDescriptors();
        createPipelines(*serviceProvider);
    }

    VirtualShadowMap::~VirtualShadowMap()
    {
        auto& dev = mDevice->Get();
        mDevice->WaitIdle();
        for (auto pipeline : mComputePipelines)
            if (pipeline)
                dev.destroyPipeline(pipeline);
        dev.destroyPipeline(mRasterPipeline);
        dev.destroyPipelineLayout(mComputeLayout);
        dev.destroyPipelineLayout(mRasterLayout);
        dev.destroyFramebuffer(mFramebuffer);
        dev.destroyRenderPass(mRenderPass);
        dev.destroyDescriptorPool(mDescriptorPool);
        dev.destroyDescriptorSetLayout(mSetLayout);
        dev.destroySampler(mSampler);
    }

    VirtualShadowMap::Pool::~Pool()
    {
        device->Get().destroyImageView(view);
        if (image)
            device->GetAllocator()->DestroyImage(
                static_cast<VkImage>(image), memory);
    }

    void VirtualShadowMap::createBuffers()
    {
        const auto storage =
            [&](const vk::DeviceSize bytes, const BufferUsage usage) {
                return BufferBuilder(mDevice)
                    .SetUsage(usage)
                    .SetDeviceLocal()
                    .SetSize(bytes)
                    .Build();
            };
        constexpr auto entryBytes =
            vk::DeviceSize { kVsmTotalEntries } * sizeof(std::uint32_t);

        mUniforms = BufferBuilder(mDevice)
                        .SetUsage(BufferUsage::Uniform)
                        .SetSize(sizeof(VsmUniformBuffer) * mFrameCount)
                        .Build();
        // Host-written per frame.
        mLevels = BufferBuilder(mDevice)
                      .SetUsage(BufferUsage::Storage)
                      .SetSize(kLevelsStride * mFrameCount)
                      .Build();
        mLightViewTable =
            BufferBuilder(mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(kLightViewsStride * mFrameCount)
                .Build();
        mPageTable    = storage(entryBytes, BufferUsage::Storage);
        mPageAbs      = storage(entryBytes, BufferUsage::Storage);
        mPageLastUsed = storage(entryBytes, BufferUsage::Storage);
        mRequests     = storage(entryBytes, BufferUsage::Storage);
        // Keep both lists at their maximum (32 KiB together) across resizes.
        constexpr auto listBytes = 4096u * sizeof(std::uint32_t);
        mFreeList                = storage(listBytes, BufferUsage::Storage);
        mDirtyList               = storage(listBytes, BufferUsage::Storage);
        mState         = storage(sizeof(VsmState), BufferUsage::Indirect);
        mDraws         = storage(vk::DeviceSize { mMaxDraws } *
                                     sizeof(vk::DrawIndexedIndirectCommand),
                                 BufferUsage::Indirect);
        mStatsReadback = BufferBuilder(mDevice)
                             .SetUsage(BufferUsage::Readback)
                             .SetSize(32 * mFrameCount)
                             .Build();
        mDrawRecords =
            storage(vk::DeviceSize { mMaxDraws } * sizeof(glm::uvec4),
                    BufferUsage::Storage);
    }

    void VirtualShadowMap::createPool(std::uint32_t pages)
    {
        if (pages)
            pages = std::clamp(pages, 64u, 4096u) / kVsmPoolPagesPerRow *
                    kVsmPoolPagesPerRow;
        // Keep all in-flight images intact. On allocation pressure retry
        // with half as many rows, down to the disabled 1x1 image.
        for (;;)
        {
            try
            {
                allocatePool(pages);
                return;
            }
            catch (const vk::SystemError& error)
            {
                if (pages == 0 ||
                    error.code() != vk::make_error_code(
                                        vk::Result::eErrorOutOfDeviceMemory))
                    throw;
                pages =
                    (pages / (2 * kVsmPoolPagesPerRow)) * kVsmPoolPagesPerRow;
            }
        }
    }

    void VirtualShadowMap::allocatePool(std::uint32_t pages)
    {
        auto pool        = skr::MakeArc<Pool>();
        pool->device     = mDevice;
        const auto width = pages ? kVsmPoolPagesPerRow * kVsmPageSize : 1u;
        const auto height =
            pages ? (pages / kVsmPoolPagesPerRow) * kVsmPageSize : 1u;

        const auto info =
            vk::ImageCreateInfo()
                .setImageType(vk::ImageType::e2D)
                .setFormat(vk::Format::eR32Uint)
                .setExtent(vk::Extent3D(width, height, 1))
                .setMipLevels(1)
                .setArrayLayers(1)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setTiling(vk::ImageTiling::eOptimal)
                .setUsage(vk::ImageUsageFlagBits::eStorage |
                          vk::ImageUsageFlagBits::eSampled)
                .setSharingMode(vk::SharingMode::eExclusive)
                .setInitialLayout(vk::ImageLayout::eUndefined);

        auto&      allocator = mDevice->GetAllocator();
        const auto created =
            allocator->CreateImage(static_cast<VkImageCreateInfo>(info), 1.0f);
        pool->image  = vk::Image(static_cast<VkImage>(created.image));
        pool->memory = created.allocation;

        pool->view = mDevice->Get().createImageView(
            vk::ImageViewCreateInfo()
                .setImage(pool->image)
                .setViewType(vk::ImageViewType::e2D)
                .setFormat(vk::Format::eR32Uint)
                .setSubresourceRange(
                    vk::ImageSubresourceRange()
                        .setAspectMask(vk::ImageAspectFlagBits::eColor)
                        .setLevelCount(1)
                        .setLayerCount(1)));

        mPool      = std::move(pool);
        mPoolPages = pages;
        if (mSampler)
            return;
        mSampler = mDevice->Get().createSampler(
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eNearest)
                .setMinFilter(vk::Filter::eNearest)
                .setMipmapMode(vk::SamplerMipmapMode::eNearest)
                .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
                .setAddressModeW(vk::SamplerAddressMode::eClampToEdge));
    }

    void VirtualShadowMap::initPoolLayout(skr::ServiceProvider& sp)
    {
        // Lighting binds the pool even when shadows are off and Render never
        // runs, so it must be in GENERAL from the start.
        const auto commandPool =
            sp.GetService<CommandPoolBuilder>()->SetCount(1).Build();
        const auto cb = commandPool->CreateCommandBuffer();
        cb.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
        transitionPool(cb);
        cb.end();
        mDevice->SubmitAndWait(
            mDevice->GetTransferQueue(),
            vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(&cb));
        commandPool->FreeCommandBuffer(cb);
    }

    void VirtualShadowMap::transitionPool(vk::CommandBuffer cb)
    {
        const auto toGeneral =
            vk::ImageMemoryBarrier()
                .setSrcAccessMask({})
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite)
                .setOldLayout(vk::ImageLayout::eUndefined)
                .setNewLayout(vk::ImageLayout::eGeneral)
                .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                .setImage(mPool->image)
                .setSubresourceRange(vk::ImageSubresourceRange(
                    vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                           vk::PipelineStageFlagBits::eAllCommands, {}, {}, {},
                           toGeneral);
    }

    void VirtualShadowMap::PrepareFrame(vk::CommandBuffer cb,
                                        vk::DescriptorSet lighting,
                                        std::uint32_t     frameIndex)
    {
        const auto slot = frameIndex % mFrameCount;
        auto settings   = HasFlag(mOptions->renderFlags, RenderFlags::Shadows)
                              ? GetVsmSettings(*mOptions)
                              : ShadowSettingsFor(ShadowQuality::Off);
        if (settings.physicalPages != mPoolPages)
        {
            createPool(settings.physicalPages);
            if (mPoolPages != settings.physicalPages)
            {
                if (mPoolPages)
                    settings.physicalPages = mOptions->vsmPhysicalPages =
                        mPoolPages;
                else
                {
                    ApplyShadowQuality(*mOptions, ShadowQuality::Off);
                    settings = ShadowSettingsFor(ShadowQuality::Off);
                }
            }
            transitionPool(cb);
            InvalidateAll();
        }
        if (settings != mSettings)
        {
            if (settings.maxLocalViews != mSettings.maxLocalViews)
                InvalidateAll();
            mSettings            = settings;
            mPoolLodBias         = 0.f;
            mStats               = {};
            mStats.physicalPages = mPoolPages;
            std::ranges::fill(mPendingStats, VsmStats {});
        }

        if (mFramePools[slot] == mPool)
            return;
        const vk::DescriptorImageInfo storage(
            {}, PoolView(), vk::ImageLayout::eGeneral);
        const vk::DescriptorImageInfo sampled(
            mSampler, PoolView(), vk::ImageLayout::eGeneral);
        using T = vk::DescriptorType;
        const std::array writes {
            vk::WriteDescriptorSet(
                mSets[slot], 8, 0, 1, T::eStorageImage, &storage),
            vk::WriteDescriptorSet(
                lighting, 23, 0, 1, T::eStorageImage, &storage),
            vk::WriteDescriptorSet(
                lighting, 24, 0, 1, T::eCombinedImageSampler, &sampled)
        };
        mDevice->Get().updateDescriptorSets(writes, nullptr);
        mFramePools[slot] = mPool;
        // A debug view can skip Render while a lighting consumer still
        // binds this set. Never address a new image with the old UBO.
        if (!mPoolPages ||
            !DebugViewNeedsShadowData(mOptions->deferredDebugView))
        {
            const VsmUniformBuffer disabled {};
            mUniforms->Copy(&disabled, sizeof(disabled),
                            slot * sizeof(disabled));
            std::fill(mLightViews.begin(), mLightViews.end(), kVsmNoView);
            mLightViewTable->Copy(mLightViews.data(), kLightViewsStride,
                                  slot * kLightViewsStride);
        }
    }

    void VirtualShadowMap::createDescriptors()
    {
        constexpr auto stages = vk::ShaderStageFlagBits::eCompute |
                                vk::ShaderStageFlagBits::eVertex |
                                vk::ShaderStageFlagBits::eFragment;
        const auto     binding =
            [&](const std::uint32_t index, const vk::DescriptorType type) {
                return vk::DescriptorSetLayoutBinding()
                    .setBinding(index)
                    .setDescriptorType(type)
                    .setDescriptorCount(1)
                    .setStageFlags(stages);
            };
        using T = vk::DescriptorType;
        const std::array bindings {
            binding(0, T::eUniformBuffer),
            binding(1, T::eStorageBuffer),
            binding(2, T::eStorageBuffer),
            binding(3, T::eStorageBuffer),
            binding(4, T::eStorageBuffer),
            binding(5, T::eStorageBuffer),
            binding(6, T::eStorageBuffer),
            binding(7, T::eStorageBuffer),
            binding(8, T::eStorageImage),
            binding(9, T::eCombinedImageSampler),
            binding(10, T::eCombinedImageSampler),
            binding(11, T::eStorageBuffer),
            binding(12, T::eStorageBuffer),
            binding(13, T::eStorageBuffer),
            binding(14, T::eStorageBuffer),
            binding(15, T::eStorageBuffer),
            binding(16, T::eStorageBuffer),
            binding(17, T::eStorageBuffer),
            binding(18, T::eStorageBuffer),
            binding(19, T::eStorageBuffer),
            binding(20, T::eStorageBuffer),
        };
        mSetLayout = mDevice->Get().createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        const std::array poolSizes {
            vk::DescriptorPoolSize(T::eUniformBuffer, mFrameCount),
            vk::DescriptorPoolSize(T::eStorageBuffer, 17 * mFrameCount),
            vk::DescriptorPoolSize(T::eStorageImage, mFrameCount),
            vk::DescriptorPoolSize(T::eCombinedImageSampler, 2 * mFrameCount),
        };
        mDescriptorPool = mDevice->Get().createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                mFrameCount));

        const std::vector layouts(mFrameCount, mSetLayout);
        mSets = mDevice->Get().allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo()
                .setDescriptorPool(mDescriptorPool)
                .setSetLayouts(layouts));

        // Frame-independent bindings; 9-14, 19 and 20 are written per
        // frame.
        for (std::uint32_t frame = 0; frame < mFrameCount; ++frame)
        {
            const auto set   = mSets[frame];
            const auto whole = [](const skr::Arc<Buffer>& buffer) {
                return vk::DescriptorBufferInfo(
                    buffer->Get(), 0, vk::WholeSize);
            };
            const auto ubo     = UniformInfo(frame);
            const auto table   = whole(mPageTable);
            const auto abs     = whole(mPageAbs);
            const auto used    = whole(mPageLastUsed);
            const auto req     = whole(mRequests);
            const auto free    = whole(mFreeList);
            const auto state   = whole(mState);
            const auto dirty   = whole(mDirtyList);
            const auto draws   = whole(mDraws);
            const auto records = whole(mDrawRecords);
            const auto levels  = LevelsInfo(frame);
            const auto views   = LightViewsInfo(frame);
            const auto pool    = vk::DescriptorImageInfo(
                {}, PoolView(), vk::ImageLayout::eGeneral);

            const auto write = [&](const std::uint32_t index, const T type) {
                return vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(index)
                    .setDescriptorCount(1)
                    .setDescriptorType(type);
            };
            const std::array writes {
                write(0, T::eUniformBuffer).setBufferInfo(ubo),
                write(1, T::eStorageBuffer).setBufferInfo(table),
                write(2, T::eStorageBuffer).setBufferInfo(abs),
                write(3, T::eStorageBuffer).setBufferInfo(used),
                write(4, T::eStorageBuffer).setBufferInfo(req),
                write(5, T::eStorageBuffer).setBufferInfo(free),
                write(6, T::eStorageBuffer).setBufferInfo(state),
                write(7, T::eStorageBuffer).setBufferInfo(dirty),
                write(8, T::eStorageImage).setImageInfo(pool),
                write(15, T::eStorageBuffer).setBufferInfo(draws),
                write(16, T::eStorageBuffer).setBufferInfo(records),
                write(17, T::eStorageBuffer).setBufferInfo(levels),
                write(18, T::eStorageBuffer).setBufferInfo(views),
            };
            mDevice->Get().updateDescriptorSets(writes, nullptr);
        }
    }

    void VirtualShadowMap::createPipelines(skr::ServiceProvider& sp)
    {
        auto&       dev  = mDevice->Get();
        const auto& root = sp.GetService<EngineOptions>()->shaderRoot;
        const auto  load = [&](const char* relative) {
            return sp.GetService<ShaderModuleBuilder>()
                ->SetFilePath(root + "/" + relative)
                .Build()
                ->Get();
        };

        // --- Page management compute (one pipeline per mode) ---
        mComputeLayout = dev.createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(mSetLayout));

        const auto compute = load("Shadow/vsm.comp.spv");
        for (std::uint32_t mode = 0; mode < mComputePipelines.size(); ++mode)
        {
            const auto entry =
                vk::SpecializationMapEntry(0, 0, sizeof(std::uint32_t));
            const auto spec =
                vk::SpecializationInfo(1, &entry, sizeof(std::uint32_t), &mode);
            const auto stage =
                vk::PipelineShaderStageCreateInfo()
                    .setStage(vk::ShaderStageFlagBits::eCompute)
                    .setModule(compute)
                    .setPName("main")
                    .setPSpecializationInfo(&spec);
            mComputePipelines[mode] =
                dev.createComputePipeline(mDevice->GetPipelineCache(),
                                          vk::ComputePipelineCreateInfo()
                                              .setStage(stage)
                                              .setLayout(mComputeLayout))
                    .value;
        }
        dev.destroyShaderModule(compute);

        // --- Raster into the physical pool (no attachments) ---
        const auto subpass = vk::SubpassDescription().setPipelineBindPoint(
            vk::PipelineBindPoint::eGraphics);
        mRenderPass = dev.createRenderPass(
            vk::RenderPassCreateInfo().setSubpasses(subpass));
        mFramebuffer = dev.createFramebuffer(
            vk::FramebufferCreateInfo()
                .setRenderPass(mRenderPass)
                .setWidth(kVsmRasterSize)
                .setHeight(kVsmRasterSize)
                .setLayers(1));

        const std::array setLayouts {
            mBones->GetLayout(), mMaterials->GetBindlessLayout(), mSetLayout
        };
        mRasterLayout = dev.createPipelineLayout(
            vk::PipelineLayoutCreateInfo().setSetLayouts(setLayouts));

        const auto       vert = load("Shadow/vsm_raster.vert.spv");
        const auto       frag = load("Shadow/vsm_raster.frag.spv");
        const std::array stages {
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eVertex)
                .setModule(vert)
                .setPName("main"),
            vk::PipelineShaderStageCreateInfo()
                .setStage(vk::ShaderStageFlagBits::eFragment)
                .setModule(frag)
                .setPName("main"),
        };

        const auto bindings = GetVertexBindingDescription();
        using F             = vk::Format;
        const std::array attributes {
            vk::VertexInputAttributeDescription(
                0, 0, F::eR32G32B32Sfloat, offsetof(Vertex, position)),
            vk::VertexInputAttributeDescription(
                4, 0, F::eR32G32Sfloat, offsetof(Vertex, texCoord)),
            vk::VertexInputAttributeDescription(
                14, 0, F::eR32G32B32A32Uint, offsetof(Vertex, joints)),
            vk::VertexInputAttributeDescription(
                15, 0, F::eR32G32B32A32Sfloat, offsetof(Vertex, weights)),
            vk::VertexInputAttributeDescription(
                5, 1, F::eR32G32B32A32Sfloat, 0),
            vk::VertexInputAttributeDescription(
                6, 1, F::eR32G32B32A32Sfloat, sizeof(glm::vec4)),
            vk::VertexInputAttributeDescription(
                7, 1, F::eR32G32B32A32Sfloat, sizeof(glm::vec4) * 2),
            vk::VertexInputAttributeDescription(
                8, 1, F::eR32G32B32A32Sfloat, sizeof(glm::vec4) * 3),
            vk::VertexInputAttributeDescription(
                13, 1, F::eR32G32B32A32Uint,
                offsetof(InstanceTransform, materialId)),
        };
        const auto vertexInput =
            vk::PipelineVertexInputStateCreateInfo()
                .setVertexBindingDescriptions(bindings)
                .setVertexAttributeDescriptions(attributes);
        const auto assembly =
            vk::PipelineInputAssemblyStateCreateInfo().setTopology(
                vk::PrimitiveTopology::eTriangleList);
        const auto viewport = vk::PipelineViewportStateCreateInfo()
                                  .setViewportCount(1)
                                  .setScissorCount(1);
        const auto raster =
            vk::PipelineRasterizationStateCreateInfo()
                .setPolygonMode(vk::PolygonMode::eFill)
                .setCullMode(vk::CullModeFlagBits::eNone)
                .setFrontFace(vk::FrontFace::eCounterClockwise)
                .setLineWidth(1.0f);
        const auto multisample =
            vk::PipelineMultisampleStateCreateInfo().setRasterizationSamples(
                vk::SampleCountFlagBits::e1);
        const auto       depth = vk::PipelineDepthStencilStateCreateInfo();
        const std::array dynamics { vk::DynamicState::eViewport,
                                    vk::DynamicState::eScissor };
        const auto       dynamic =
            vk::PipelineDynamicStateCreateInfo().setDynamicStates(dynamics);

        mRasterPipeline =
            dev.createGraphicsPipeline(
                   mDevice->GetPipelineCache(),
                   vk::GraphicsPipelineCreateInfo()
                       .setStages(stages)
                       .setPVertexInputState(&vertexInput)
                       .setPInputAssemblyState(&assembly)
                       .setPViewportState(&viewport)
                       .setPRasterizationState(&raster)
                       .setPMultisampleState(&multisample)
                       .setPDepthStencilState(&depth)
                       .setPDynamicState(&dynamic)
                       .setLayout(mRasterLayout)
                       .setRenderPass(mRenderPass)
                       .setSubpass(0))
                .value;
        dev.destroyShaderModule(vert);
        dev.destroyShaderModule(frag);
    }

    vk::DescriptorBufferInfo VirtualShadowMap::UniformInfo(
        const std::uint32_t frameIndex) const
    {
        return vk::DescriptorBufferInfo(
            mUniforms->Get(),
            vk::DeviceSize { frameIndex % mFrameCount } *
                sizeof(VsmUniformBuffer),
            sizeof(VsmUniformBuffer));
    }

    vk::DescriptorBufferInfo VirtualShadowMap::LevelsInfo(
        const std::uint32_t frameIndex) const
    {
        return vk::DescriptorBufferInfo(
            mLevels->Get(), (frameIndex % mFrameCount) * kLevelsStride,
            kLevelsStride);
    }

    vk::DescriptorBufferInfo VirtualShadowMap::LightViewsInfo(
        const std::uint32_t frameIndex) const
    {
        return vk::DescriptorBufferInfo(
            mLightViewTable->Get(),
            (frameIndex % mFrameCount) * kLightViewsStride,
            kLightViewsStride);
    }

    std::uint32_t VirtualShadowMap::ActiveLocalViews() const
    {
        return std::popcount(mViewMask);
    }

    vk::DescriptorBufferInfo VirtualShadowMap::PageTableInfo() const
    {
        return vk::DescriptorBufferInfo(mPageTable->Get(), 0, vk::WholeSize);
    }

    void VirtualShadowMap::SetLights(const LightService& lights,
                                     const glm::vec3&    cameraPos,
                                     const bool          shadowsEnabled)
    {
        struct Candidate
        {
            std::uint32_t id;
            const Light*  light;
            float         range;
            float         priority;
        };
        std::vector<Candidate> candidates;

        mHasLight = false;
        if (shadowsEnabled)
        {
            const auto slots = LightServiceGpu::SlotCount(lights);
            for (std::uint32_t id = 0; id < slots && id < kMaxLights; ++id)
            {
                const auto  handle = LightHandle { id };
                const auto* light  = lights.GetLight(handle);
                if (!light ||
                    !HasFlag(lights.GetLightTypeFlags(light->type),
                             LightFlags::Enabled) ||
                    !HasFlag(light->flags, LightFlags::Enabled) ||
                    !HasFlag(light->flags, LightFlags::CastShadows) ||
                    light->intensity <= 0.0f)
                    continue;

                if (light->type == LightType::Directional)
                {
                    if (!mHasLight)
                    {
                        const auto len = glm::length(light->direction);
                        mLightDir = len > 1e-6f ? light->direction / len
                                                : glm::vec3(0.0f, -1.0f, 0.0f);
                        mLightId  = id;
                        mHasLight = true;
                    }
                    continue;
                }
                if (light->type == LightType::Area)
                    continue;

                const float range = EffectiveLightRange(*light);
                // Lights reaching the camera first, then by how far their
                // influence starts.
                const float priority = std::max(
                    0.0f, glm::length(light->position - cameraPos) - range);
                candidates.push_back({ id, light, range, priority });
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](const Candidate& a, const Candidate& b) {
                             return a.priority < b.priority;
                         });

        // Budget the views in priority order.
        std::vector<const Candidate*> selected;
        std::uint32_t                 used = 0;
        for (const auto& c : candidates)
        {
            const std::uint32_t need =
                c.light->type == LightType::Point ? 6u : 1u;
            if (used + need > mSettings.maxLocalViews)
                continue;
            used += need;
            selected.push_back(&c);
        }

        // The automatic range follows intensity (flickering lights). A
        // shrinking range needs no re-render (the cached pages just hold a
        // few casters too many), so only a clear growth resets the views.
        const auto changed = [](const LocalLight& a, const Candidate& c) {
            const bool point = c.light->type == LightType::Point;
            return glm::length(a.position - c.light->position) > 1e-4f ||
                   (!point &&
                    (glm::length(a.direction - c.light->direction) > 1e-4f ||
                     std::abs(a.outerCutoff - c.light->outerCutoff) > 1e-5f)) ||
                   c.range > a.range * 1.1f;
        };
        const auto store =
            [](LocalLight& l, const Candidate& c, const bool reset) {
                l.position    = c.light->position;
                l.direction   = c.light->direction;
                l.outerCutoff = c.light->outerCutoff;
                l.range       = reset ? c.range : std::max(l.range, c.range);
            };

        // Keep the slots of lights still selected (their cache survives),
        // release the rest.
        VsmViewSlots            slots;
        std::vector<LocalLight> next;
        std::vector<bool>       placed(selected.size(), false);
        for (const auto& old : mLocalLights)
        {
            bool kept = false;
            for (std::size_t s = 0; s < selected.size() && !kept; ++s)
            {
                const auto&         c = *selected[s];
                const std::uint32_t views =
                    c.light->type == LightType::Point ? 6u : 1u;
                if (placed[s] || c.id != old.lightId || views != old.views ||
                    old.base + views > mSettings.maxLocalViews)
                    continue;
                slots.Reserve(old.base, views);
                kept             = true;
                placed[s]        = true;
                auto       light = old;
                const bool reset = changed(light, c);
                if (reset)
                    for (std::uint32_t v = 0; v < light.views; ++v)
                        mViews[light.base + v].reset = true;
                store(light, c, reset);
                next.push_back(light);
            }
            if (!kept)
                for (std::uint32_t v = 0; v < old.views; ++v)
                    mViews[old.base + v] = LocalView {};
        }

        // Place the newly selected lights (first fit).
        for (std::size_t s = 0; s < selected.size(); ++s)
        {
            if (placed[s])
                continue;
            const auto&         c = *selected[s];
            const std::uint32_t views =
                c.light->type == LightType::Point ? 6u : 1u;
            const auto base = slots.Find(views, mSettings.maxLocalViews);
            if (base == kVsmNoView)
                break;
            slots.Reserve(base, views);
            for (std::uint32_t v = 0; v < views; ++v)
                mViews[base + v] = LocalView { c.id, v, true };
            LocalLight light {};
            light.lightId = c.id;
            light.base    = base;
            light.views   = views;
            store(light, c, true);
            next.push_back(light);
        }
        // A point light may fit the budget with no contiguous six-slot gap.
        // Only repack when first fit failed, preserving cache on normal frames.
        if (next.size() != selected.size())
        {
            next.clear();
            mViews.fill({});
            slots              = {};
            std::uint32_t base = 0;
            for (const auto* c : selected)
            {
                LocalLight light {};
                light.lightId = c->id;
                light.base    = base;
                light.views   = c->light->type == LightType::Point ? 6u : 1u;
                store(light, *c, true);
                slots.Reserve(base, light.views);
                for (std::uint32_t face = 0; face < light.views; ++face)
                    mViews[base++] = LocalView { c->id, face, true };
                next.push_back(light);
            }
        }
        mLocalLights = std::move(next);
        mViewMask    = slots.occupied;

        std::fill(mLightViews.begin(), mLightViews.end(), kVsmNoView);
        for (const auto& light : mLocalLights)
            mLightViews[light.lightId] = light.base;
    }

    void VirtualShadowMap::writeLevels(const glm::vec2&    cameraLight,
                                       const glm::mat4&    lightView,
                                       const std::uint32_t frameIndex)
    {
        std::vector<VsmLevelGpu> levels(
            kVsmLevelCount + mSettings.maxLocalViews * kVsmLocalMips);

        // Sun clipmap levels: an orthographic window snapped to pages.
        for (std::uint32_t level = 0; level < kVsmLevelCount; ++level)
        {
            const float window =
                kVsmFirstLevelWidth * static_cast<float>(1u << level);
            const float      pageWorld = window / kVsmPagesPerAxis;
            const glm::ivec2 originPage =
                glm::ivec2(glm::floor(cameraLight / pageWorld)) -
                glm::ivec2(kVsmPagesPerAxis / 2);
            const glm::vec2 origin = glm::vec2(originPage) * pageWorld;

            auto& l    = levels[level];
            l.viewProj = glm::ortho(origin.x, origin.x + window, origin.y,
                                    origin.y + window, -1.0f, 1.0f) *
                         lightView;
            l.origin   = glm::vec4(origin, window / kVsmVirtualSize, pageWorld);
            l.originPage = glm::ivec4(originPage, 0, 0);
            l.info = glm::ivec4(kVsmPagesPerAxis, level * kVsmPagesPerLevel,
                                kVsmLevelDirectional, 0);
        }

        // Spot / point views: a perspective view per spot / cube face.
        for (std::uint32_t view = 0; view < mSettings.maxLocalViews; ++view)
        {
            auto&             slot  = mViews[view];
            const LocalLight* owner = nullptr;
            for (const auto& light : mLocalLights)
                if (light.lightId == slot.lightId)
                    owner = &light;

            glm::mat4 viewProj { 1.0f };
            glm::vec4 origin {};
            glm::vec4 axis {};
            int       flags = slot.reset ? kVsmLevelReset : 0;
            if (!owner)
                flags |= kVsmLevelInactive;
            else
            {
                const bool point = owner->views == 6;
                glm::vec3  forward;
                float      tanHalf;
                if (point)
                {
                    forward = kCubeFaces[slot.face];
                    tanHalf = kPointFaceTanHalf;
                }
                else
                {
                    forward = glm::normalize(owner->direction);
                    const float halfAngle =
                        std::acos(std::clamp(owner->outerCutoff, -1.0f, 1.0f));
                    tanHalf =
                        std::tan(std::clamp(halfAngle + 0.05f, 0.1f, 1.5f));
                }
                const float range = std::max(owner->range, 0.1f);
                viewProj = glm::perspective(2.0f * std::atan(tanHalf), 1.0f,
                                            0.05f, range) *
                           glm::lookAt(owner->position,
                                       owner->position + forward,
                                       UpFor(forward));
                origin   = glm::vec4(owner->position, range);
                axis     = glm::vec4(forward, tanHalf);
            }
            slot.reset = false;

            const auto entryBase =
                kVsmDirectionalEntries + view * kVsmLocalViewEntries;
            for (std::uint32_t mip = 0; mip < kVsmLocalMips; ++mip)
            {
                auto& l = levels[kVsmLevelCount + view * kVsmLocalMips + mip];
                l.viewProj = viewProj;
                l.origin   = origin;
                l.axis     = axis;
                l.info     = glm::ivec4(kVsmLocalPagesPerAxis >> mip,
                                        entryBase + LocalMipEntryOffset(mip),
                                        kVsmLevelLocal, flags);
            }
        }

        const auto frame = frameIndex % mFrameCount;
        mLevels->Copy(levels.data(), levels.size() * sizeof(VsmLevelGpu),
                      frame * kLevelsStride);
        mLightViewTable->Copy(mLightViews.data(), kLightViewsStride,
                              frame * kLightViewsStride);
    }

    void VirtualShadowMap::writeFrameDescriptors(
        IndirectDrawSystem& indirect, const skr::Arc<Image>& depthImage,
        const skr::Arc<Image>& normalImage, const LightInputs& lightInputs,
        const std::uint32_t frameIndex)
    {
        const auto scene = indirect.PrepareSceneGpuView();
        // Bound even without a scene: descriptors must stay valid.
        const auto fallback = mDrawRecords->Get();
        const auto buffer   = [&](const vk::Buffer b) {
            return vk::DescriptorBufferInfo(b ? b : fallback, 0, vk::WholeSize);
        };
        const auto meshInfo   = buffer(scene.meshInfo);
        const auto meshLods   = buffer(scene.meshLods);
        const auto instances  = buffer(scene.instances);
        const auto transforms = buffer(scene.transforms);
        const auto lightData =
            lightInputs.lightData.buffer ? lightInputs.lightData
                                         : buffer(vk::Buffer {});
        const auto tiles = buffer(lightInputs.tiles);
        const auto depth = vk::DescriptorImageInfo(
            mSampler, depthImage->GetImageView(),
            vk::ImageLayout::eDepthStencilReadOnlyOptimal);
        const auto normal =
            vk::DescriptorImageInfo(mSampler, normalImage->GetImageView(),
                                    vk::ImageLayout::eShaderReadOnlyOptimal);

        const auto set = mSets[frameIndex % mFrameCount];
        const auto write =
            [&](const std::uint32_t index, const vk::DescriptorType type) {
                return vk::WriteDescriptorSet()
                    .setDstSet(set)
                    .setDstBinding(index)
                    .setDescriptorCount(1)
                    .setDescriptorType(type);
            };
        using T = vk::DescriptorType;
        const std::array writes {
            write(9, T::eCombinedImageSampler).setImageInfo(depth),
            write(10, T::eCombinedImageSampler).setImageInfo(normal),
            write(11, T::eStorageBuffer).setBufferInfo(meshInfo),
            write(12, T::eStorageBuffer).setBufferInfo(meshLods),
            write(13, T::eStorageBuffer).setBufferInfo(instances),
            write(14, T::eStorageBuffer).setBufferInfo(transforms),
            write(19, T::eStorageBuffer).setBufferInfo(lightData),
            write(20, T::eStorageBuffer).setBufferInfo(tiles),
        };
        mDevice->Get().updateDescriptorSets(writes, nullptr);
    }

    void VirtualShadowMap::dispatch(const vk::CommandBuffer cb,
                                    const std::uint32_t     mode,
                                    const std::uint32_t     groupsX,
                                    const std::uint32_t     groupsY,
                                    const std::uint32_t     frameIndex) const
    {
        if (groupsX == 0 || groupsY == 0)
            return;
        cb.bindPipeline(vk::PipelineBindPoint::eCompute,
                        mComputePipelines[mode]);
        cb.bindDescriptorSets(vk::PipelineBindPoint::eCompute, mComputeLayout,
                              0, mSets[frameIndex % mFrameCount], {});
        cb.dispatch(groupsX, groupsY, 1);
    }

    void VirtualShadowMap::Render(
        const skr::Arc<CommandPool>& commandPool,
        IndirectDrawSystem&          indirect,
        const skr::Arc<Image>&       depthImage,
        const skr::Arc<Image>&       normalImage,
        const LightInputs&           lightInputs,
        const glm::mat4&             view,
        const glm::mat4&             projection,
        const vk::Extent2D           extent,
        const bool                   reverseZ,
        const std::uint32_t          frameIndex)
    {
        if (!mPoolPages || !depthImage || !normalImage || extent.width == 0 ||
            extent.height == 0)
            return;

        auto cb = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(cb, DebugLabel::Shadow);

        // Page-pool feedback from the last use of this frame slot (its
        // fence has been waited on): allocations that failed mean the
        // requested resolution does not fit, so coarsen everything a bit;
        // with plenty of free pages, slowly refine again.
        auto& pending = mPendingStats[frameIndex % mFrameCount];
        if (pending.valid)
        {
            mStatsReadback->InvalidateForHostRead();
            const auto* stats = reinterpret_cast<const std::int32_t*>(
                static_cast<const std::uint8_t*>(mStatsReadback->GetMapped()) +
                (frameIndex % mFrameCount) * 32);
            const auto freePages        = stats[0];
            const auto failed           = stats[4];
            mStats                      = pending;
            mStats.freePages            = freePages;
            mStats.requestedAllocations = stats[1];
            mStats.dirtyPages           = stats[2];
            mStats.requestedDraws       = stats[3];
            mStats.emittedDraws = std::min(mStats.requestedDraws, mMaxDraws);
            mStats.failedAllocations = failed;
            if (failed > 0)
                mPoolLodBias = std::min(mPoolLodBias + 0.25f, 4.0f);
            else if (freePages > static_cast<std::int32_t>(mPoolPages / 4))
                mPoolLodBias = std::max(mPoolLodBias - 0.02f, 0.0f);
        }

        // --- CPU: clipmap placement and invalidation triggers ---
        const auto instanceCount = indirect.GetInstanceCount();
        if (instanceCount != mLastInstanceCount)
            mResetPending = true; // instances added / removed / reordered
        mLastInstanceCount = instanceCount;
        if (mHasLight && glm::length(mLightDir - mLastLightDir) > 1e-5f)
            mResetPending = true;
        mLastLightDir = mLightDir;

        const auto      lightView = LightViewFor(mLightDir);
        const glm::vec3 cameraPos = glm::inverse(view)[3];
        const glm::vec2 cameraLight =
            glm::vec2(lightView * glm::vec4(cameraPos, 1.0f));

        VsmUniformBuffer ubo {};
        ubo.lightView   = lightView;
        ubo.invViewProj = glm::inverse(projection * view);
        ubo.lightDir    = glm::vec4(mLightDir, mHasLight ? 1.0f : 0.0f);
        // World size of one pixel at 1 m (vertical FOV), scaled by quality.
        const float pixelPerMeter =
            2.0f /
            (std::abs(projection[1][1]) * static_cast<float>(extent.height));
        ubo.cameraPos = glm::vec4(cameraPos,
                                  pixelPerMeter * mSettings.resolutionScale *
                                      std::exp2(mPoolLodBias));
        ubo.lod       = glm::vec4(mSettings.localTexelScale, 0.f, 0.f, 0.f);
        ubo.limits    = glm::uvec4(VsmEntryCount(mSettings.maxLocalViews),
                                   static_cast<std::uint32_t>(mViewMask),
                                   static_cast<std::uint32_t>(mViewMask >> 32),
                                   mSettings.maxLocalViews);
        ubo.info = glm::uvec4(++mFrameCounter, kVsmPoolPagesPerRow, mLightId,
                              reverseZ ? 1u : 0u);
        ubo.extent =
            glm::uvec4(extent.width, extent.height, instanceCount, mMaxDraws);
        ubo.bias =
            glm::vec4(1.5f, 1.0f, 1.0f,
                      std::clamp(mOptions->shadowMinVisibility, 0.0f, 0.95f));
        ubo.control = glm::uvec4(
            mResetPending ? 1u : 0u, mPoolPages, lightInputs.tileCountX,
            static_cast<std::uint32_t>(mSettings.filter));
        writeLevels(cameraLight, lightView, frameIndex);
        mUniforms->Copy(&ubo, sizeof(ubo),
                        vk::DeviceSize { frameIndex % mFrameCount } *
                            sizeof(VsmUniformBuffer));
        mResetPending = false;

        writeFrameDescriptors(indirect, depthImage, normalImage, lightInputs,
                              frameIndex);

        // The previous frame's lighting / raster must be done with the
        // shared page table, pool and draw buffers (WAR).
        const auto prior =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite |
                                  vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eIndirectCommandRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite);
        cb.pipelineBarrier(
            vk::PipelineStageFlagBits::eFragmentShader |
                vk::PipelineStageFlagBits::eDrawIndirect |
                vk::PipelineStageFlagBits::eComputeShader |
                vk::PipelineStageFlagBits::eTransfer |
                vk::PipelineStageFlagBits::eVertexShader,
            vk::PipelineStageFlagBits::eComputeShader, {}, prior, {}, {});

        // --- GPU: page management ---
        const auto entries = ubo.limits.x;
        dispatch(cb, kModeBegin, Groups(entries), 1, frameIndex);
        ComputeBarrier(cb);
        if (mHasLight || !mLocalLights.empty())
        {
            dispatch(cb, kModeMark, (extent.width + 7) / 8,
                     (extent.height + 7) / 8, frameIndex);
            ComputeBarrier(cb);
        }
        dispatch(cb, kModeUpdate, Groups(entries), 1, frameIndex);
        ComputeBarrier(cb);
        dispatch(cb, kModeInvalidate, Groups(instanceCount), 1, frameIndex);
        ComputeBarrier(cb);
        dispatch(cb, kModeAlloc, Groups(entries), 1, frameIndex);
        ComputeBarrier(cb);
        dispatch(cb, kModeFinalize, 1, 1, frameIndex);
        ComputeBarrier(cb);
        // Clear and cull only read the dirty list / rects: no barrier
        // between them.
        dispatch(cb, kModeClear, mPoolPages, 1, frameIndex);
        dispatch(cb, kModeCull, Groups(instanceCount), 1, frameIndex);

        const auto toRaster =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eIndirectCommandRead |
                                  vk::AccessFlagBits::eShaderRead |
                                  vk::AccessFlagBits::eShaderWrite);
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                           vk::PipelineStageFlagBits::eDrawIndirect |
                               vk::PipelineStageFlagBits::eVertexShader |
                               vk::PipelineStageFlagBits::eFragmentShader,
                           {}, toRaster, {}, {});

        // --- GPU: rasterize casters into the dirty pages ---
        if (instanceCount > 0)
        {
            const auto area =
                vk::Rect2D({ 0, 0 }, { kVsmRasterSize, kVsmRasterSize });
            cb.beginRenderPass(vk::RenderPassBeginInfo()
                                   .setRenderPass(mRenderPass)
                                   .setFramebuffer(mFramebuffer)
                                   .setRenderArea(area),
                               vk::SubpassContents::eInline);
            cb.bindPipeline(vk::PipelineBindPoint::eGraphics, mRasterPipeline);
            const std::array sets { mBones->GetSet(frameIndex),
                                    mMaterials->GetBindlessSet(),
                                    mSets[frameIndex % mFrameCount] };
            cb.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,
                                  mRasterLayout, 0, sets, {});
            const auto fullViewport =
                vk::Viewport(0.0f, 0.0f, static_cast<float>(kVsmRasterSize),
                             static_cast<float>(kVsmRasterSize), 0.0f, 1.0f);
            cb.setViewport(0, fullViewport);
            cb.setScissor(0, area);
            indirect.BindInstanceGeometry();
            cb.drawIndexedIndirectCount(
                mDraws->Get(), 0, mState->Get(), kDrawCountOffset, mMaxDraws,
                sizeof(vk::DrawIndexedIndirectCommand));
            cb.endRenderPass();
        }

        // Pool stats of this frame slot, read when the slot comes back.
        {
            const auto toCopy =
                vk::MemoryBarrier()
                    .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eTransferRead);
            cb.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                               vk::PipelineStageFlagBits::eTransfer, {}, toCopy,
                               {}, {});
            cb.copyBuffer(
                mState->Get(), mStatsReadback->Get(),
                vk::BufferCopy(0, (frameIndex % mFrameCount) * 32, 32));
        }

        pending                  = {};
        pending.valid            = true;
        pending.physicalPages    = mPoolPages;
        pending.activeLocalViews = ActiveLocalViews();
        pending.lodBias          = mPoolLodBias;

        // Lighting samples the pool and page table.
        const auto toLighting =
            vk::MemoryBarrier()
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader |
                               vk::PipelineStageFlagBits::eComputeShader,
                           vk::PipelineStageFlagBits::eFragmentShader |
                               vk::PipelineStageFlagBits::eComputeShader,
                           {}, toLighting, {}, {});

        mDevice->EndDebugLabel(cb);
    }

} // namespace FREYA_NAMESPACE
