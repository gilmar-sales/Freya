#include "Freya/Asset/TexturePool.hpp"

#ifndef NDEBUG
    #undef __OPTIMIZE__
#endif
#define STB_IMAGE_IMPLEMENTATION
#include "Freya/Vendor/stb_image.h"

#ifndef NDEBUG
    #define __OPTIMIZE__ 1
#endif

#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/Texture.hpp"
#include "Freya/Asset/UploadTicketState.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Containers/SlotMap.hpp" // src/Freya/Containers (internal)
#include "Freya/Containers/SlotRecycleQueue.hpp" // src/Freya/Containers
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/TransferCommandPool.hpp"
#include "Freya/Internal/DeviceEpoch.hpp"
#include "Freya/Internal/ExpandRgbToRgba.hpp"

#include "Freya/EngineOptions.hpp"

#include <vulkan/vulkan.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr auto MegaBytes = 1024 * 1024;

        // Heap slots 0 and 1 hold the white and black fallbacks; texture slot
        // i lives at heap index i + 2 (see TextureHeapIndex).
        constexpr std::uint32_t kTextureSlotCapacity = kMaxBindlessTextures - 2;

        vk::Format ToVkFormat(const TextureFormat format)
        {
            switch (format)
            {
                case TextureFormat::Rgba8Unorm:
                    return vk::Format::eR8G8B8A8Unorm;
                case TextureFormat::R8Unorm:
                    return vk::Format::eR8Unorm;
                case TextureFormat::Bc5Unorm:
                    return vk::Format::eBc5UnormBlock;
                case TextureFormat::Bc7Unorm:
                    return vk::Format::eBc7UnormBlock;
                case TextureFormat::Rgba8Srgb:
                    return vk::Format::eR8G8B8A8Srgb;
                case TextureFormat::Bc7Srgb:
                    return vk::Format::eBc7SrgbBlock;
            }
            return vk::Format::eUndefined;
        }
    } // namespace

    namespace
    {
        // Bytes of the first `levels` mip levels of a width x height image.
        std::uint64_t mipChainBytes(
            const TextureFormat format, const std::uint32_t width,
            const std::uint32_t height, const std::uint32_t levels)
        {
            std::uint64_t total = 0;
            for (std::uint32_t level = 0; level < levels; ++level)
            {
                const auto w = std::max(1u, width >> level);
                const auto h = std::max(1u, height >> level);
                total += MipByteSize(format, w, h);
            }
            return total;
        }
    } // namespace

    struct TexturePool::Impl
    {
        skr::Arc<skr::Logger<TexturePool>>    logger;
        skr::Arc<skr::ServiceProvider>        serviceProvider;
        skr::Arc<Device>                      device;
        skr::Arc<TransferCommandPool>         transferPool;
        skr::Arc<MaterialDescriptorResources> materialsRes;
        // EngineOptions::textureAnisotropy clamped to the device limit.
        float anisotropy = 1.0f;
        // Staging buffers are leased: a busy slot backs an in-flight copy
        // (or a synchronous upload) and is reused only after it completes.
        struct StagingSlot
        {
            skr::Arc<Buffer> buffer;
            bool             busy = false;
        };
        std::vector<StagingSlot> stagingSlots;

        // Transfer submits whose fence has not signalled. The image is kept
        // alive here: the retirement timeline tracks graphics work only, so
        // it does not cover copies on the transfer queue.
        struct InFlightUpload
        {
            skr::Arc<detail::UploadTicketState> ticket;
            skr::Arc<Image>                     image;
            std::size_t                         staging;
            vk::CommandBuffer                   commandBuffer;
        };
        std::vector<InFlightUpload> inFlight;

        // Orders transfer submits. A fence only tells the host when work is
        // done; two submits touching the same image need a GPU-side order, so
        // each submit waits for the previous one on this timeline.
        vk::Semaphore transferTimeline {};
        std::uint64_t transferSubmitted = 0;

        // Memory pressure is sampled by PollMemoryPressure on the caller's
        // thread; the callback is set from that same thread.
        std::function<void(const GpuMemoryBudget&)> pressureCallback;
        double                                      pressureThreshold = 0.9;
        bool                                        pressureAbove     = false;

        static constexpr std::size_t kNoStaging = static_cast<std::size_t>(-1);

        /// RAII lease of a staging slot for synchronous work.
        struct StagingLease
        {
            Impl&       impl;
            std::size_t index;

            ~StagingLease() { impl.stagingSlots[index].busy = false; }
        };

        // Guards `textures`, `recycled` draining and bindless writes. Never
        // held across a GPU wait.
        mutable std::mutex              lock;
        SlotMap<Texture, TextureHandle> textures {
            "TexturePool: bindless texture heap exhausted", kTextureSlotCapacity
        };
        // Slots released by Destroy wait here until the device retires the
        // work that may still sample them; only then can Create reuse them.
        skr::Arc<SlotRecycleQueue> recycled;

        // Serializes GPU uploads: staging buffers and the transfer command
        // pool are not safe to share between concurrent uploads. Held across
        // the GPU wait, so it is a mutex, never a spin lock. Always taken
        // before `lock`, never while `lock` is held.
        std::mutex uploadMutex;

        /// Caller holds `uploadMutex`. Returns a slot marked busy.
        std::size_t acquireStaging(std::uint32_t size);
        /// Caller holds `uploadMutex`.
        void             releaseStaging(std::size_t index);
        skr::Arc<Buffer> createStagingBuffer(std::uint32_t size);
        /// Caller holds `uploadMutex`. Frees submits whose fence signalled.
        void pumpUploads();

        vk::Sampler makeSampler(std::uint32_t mipLevels) const;

        /// Records and submits transfer work without waiting. Returns null
        /// when the submit failed (staging is released in that case). Caller
        /// holds `uploadMutex`.
        skr::Arc<detail::UploadTicketState> beginTransfer(
            std::size_t staging, skr::Arc<Image> keepAlive,
            const std::function<void(vk::CommandBuffer)>& record);

        /// Synchronous transfer for small setup work. Caller holds
        /// `uploadMutex`.
        void runTransferAndWait(
            const std::function<void(vk::CommandBuffer)>& record);

        /// Stores an owned texture and binds it into the bindless heap; frees
        /// `sampler` again if the slot allocator is full. Caller holds `lock`.
        TextureHandle insertOwned(Texture texture);

        /// Caller holds `lock`.
        void reclaimSlots()
        {
            recycled->Drain([this](const std::uint32_t index) {
                textures.Recycle(index);
            });
        }

        /// Caller holds `lock` or has already released the handle. Resets the
        /// bindless slot and releases GPU objects once the device retires
        /// the frames that could still reference them.
        void retireSlot(TextureHandle id, skr::Arc<Image> released,
                        vk::Sampler ownedSampler);
    };

    TexturePool::TexturePool(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mImpl(std::make_unique<Impl>())
    {
        mImpl->serviceProvider = serviceProvider;
        mImpl->textures.SetGenerationBase(
            serviceProvider->GetService<DeviceEpoch>()->GenerationBase());
        mImpl->device = serviceProvider->GetService<Device>();
        const auto limits =
            serviceProvider->GetService<PhysicalDevice>()
                ->Get()
                .getProperties()
                .limits;
        mImpl->anisotropy = std::clamp(
            serviceProvider->GetService<EngineOptions>()->textureAnisotropy,
            1.0f, limits.maxSamplerAnisotropy);
        mImpl->transferPool =
            serviceProvider->GetService<TransferCommandPool>();
        mImpl->materialsRes =
            serviceProvider->GetService<MaterialDescriptorResources>();
        mImpl->logger = serviceProvider->GetService<skr::Logger<TexturePool>>();
        mImpl->recycled = skr::MakeArc<SlotRecycleQueue>();
        const auto timelineType =
            vk::SemaphoreTypeCreateInfo()
                .setSemaphoreType(vk::SemaphoreType::eTimeline)
                .setInitialValue(0);
        mImpl->transferTimeline = mImpl->device->Get().createSemaphore(
            vk::SemaphoreCreateInfo().setPNext(&timelineType));
        stbi_set_flip_vertically_on_load(true);
    }

    TexturePool::~TexturePool()
    {
        if (!mImpl || !mImpl->device)
            return;

        mImpl->device->WaitIdle();
        {
            std::scoped_lock uploadGuard(mImpl->uploadMutex);
            mImpl->pumpUploads();
        }
        mImpl->device->Get().destroySemaphore(mImpl->transferTimeline);
        mImpl->textures.ForEach([&](TextureHandle, Texture& texture) {
            if (texture.external)
                return;

            texture.image.reset();

            if (texture.sampler)
                mImpl->device->Get().destroySampler(texture.sampler);
        });
    }

    std::optional<TextureHandle> TexturePool::CreateTextureFromFile(
        std::string path, const TextureColorSpace colorSpace)
    {
        mImpl->logger->LogTrace("TexturePool::CreateTextureFromFile:");
        mImpl->logger->LogTrace("\tPath: {}", path);

        int        width, height, channels;
        const auto imageData =
            stbi_load(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);

        if (!imageData)
        {
            mImpl->logger->LogWarning("Failed to load texture: {}", path);
            return std::nullopt;
        }

        const auto id = CreateTextureFromMemory(
            imageData, static_cast<std::uint32_t>(width),
            static_cast<std::uint32_t>(height), STBI_rgb_alpha, 0, colorSpace);

        stbi_image_free(imageData);
        return id;
    }

    std::optional<TextureHandle> TexturePool::CreateTextureFromEncodedMemory(
        const std::span<const std::byte> encoded,
        const TextureColorSpace          colorSpace)
    {
        int        width    = 0;
        int        height   = 0;
        int        channels = 0;
        const auto pixels   = stbi_load_from_memory(
            reinterpret_cast<const stbi_uc*>(encoded.data()),
            static_cast<int>(encoded.size()), &width, &height, &channels,
            STBI_rgb_alpha);
        if (!pixels)
        {
            mImpl->logger->LogWarning(
                "TexturePool::CreateTextureFromEncodedMemory: not an image");
            return std::nullopt;
        }

        const auto id = CreateTextureFromMemory(
            pixels, static_cast<std::uint32_t>(width),
            static_cast<std::uint32_t>(height), STBI_rgb_alpha, 0, colorSpace);
        stbi_image_free(pixels);
        return id;
    }

    TextureHandle TexturePool::CreateTextureFromMemory(
        const void* pixels, std::uint32_t width, std::uint32_t height,
        std::uint32_t channels, std::uint32_t mipLevelCount,
        const TextureColorSpace colorSpace)
    {
        auto& i = *mImpl;
        i.logger->LogTrace("TexturePool::CreateTextureFromMemory:");
        i.logger->LogTrace("\tSize: {}x{} channels={}", width, height,
                           channels);
        i.logger->Assert(pixels != nullptr, "\tNull pixel data.");
        i.logger->Assert(width > 0 && height > 0, "\tInvalid dimensions.");
        i.logger->Assert(channels == 1 || channels == 3 || channels == 4,
                         "\tChannel count must be 1, 3 or 4.");

        std::vector<std::uint8_t> expanded;
        if (channels == 3)
        {
            expanded = detail::ExpandRgbToRgba(
                { static_cast<const std::uint8_t*>(pixels),
                  static_cast<std::size_t>(width) * height * 3 });
            pixels   = expanded.data();
            channels = 4;
        }

        const auto format =
            channels == 1 ? TextureFormat::R8Unorm
            : colorSpace == TextureColorSpace::Srgb
                ? TextureFormat::Rgba8Srgb
                : TextureFormat::Rgba8Unorm;

        // GPU upload (staging copy + SubmitAndWait) runs outside `lock`.
        const auto image = [&i, pixels, width, height, channels, mipLevelCount,
                            format] {
            std::scoped_lock uploadGuard(i.uploadMutex);
            i.pumpUploads();

            const auto stagingIndex =
                i.acquireStaging(width * height * channels);
            const Impl::StagingLease lease { i, stagingIndex };
            const auto stagingBuffer = i.stagingSlots[stagingIndex].buffer;

            auto builder =
                i.serviceProvider->GetService<ImageBuilder>()
                    ->SetUsage(ImageUsage::Texture)
                    .SetWidth(width)
                    .SetHeight(height)
                    .SetChannels(channels)
                    .SetFormat(ToVkFormat(format))
                    .SetStagingBuffer(stagingBuffer)
                    .SetData(const_cast<void*>(pixels));
            if (mipLevelCount > 0)
                builder.SetMipLevels(mipLevelCount);

            return builder.Build();
        }();
        const auto mipLevels = image->GetMipLevels();
        const auto view      = image->GetImageView();

        const auto sampler = i.makeSampler(mipLevels);

        TextureHandle handle;
        {
            std::lock_guard guard(i.lock);
            i.reclaimSlots();
            handle = i.insertOwned(Texture {
                .image        = image,
                .sampler      = sampler,
                .width        = width,
                .height       = height,
                .external     = false,
                .externalView = {},
                .format       = format,
                .gpuBytes     = mipChainBytes(format, width, height, mipLevels),
            });
        }
        i.logger->LogTrace("TexturePool::CreateTextureFromMemory id={}",
                           handle.Index());
        return handle;
    }

    bool TexturePool::SupportsFormat(const TextureFormat format) const
    {
        return mImpl->device->SupportsSampledFormat(ToVkFormat(format));
    }

    std::optional<TextureHandle> TexturePool::CreateTexture(
        const TextureFormat format, const std::uint32_t width,
        const std::uint32_t height, const std::uint32_t mipLevels)
    {
        auto& i = *mImpl;
        if (width == 0 || height == 0 || mipLevels == 0 ||
            mipLevels > FullMipChainLength(width, height))
        {
            i.logger->LogWarning("TexturePool::CreateTexture: invalid size "
                                 "{}x{} or mip count {}",
                                 width, height, mipLevels);
            return std::nullopt;
        }

        const auto vkFormat = ToVkFormat(format);
        if (!i.device->SupportsSampledFormat(vkFormat))
        {
            i.logger->LogWarning("TexturePool::CreateTexture: device cannot "
                                 "sample format {}",
                                 static_cast<int>(format));
            return std::nullopt;
        }

        const auto rawInfo = static_cast<VkImageCreateInfo>(
            vk::ImageCreateInfo()
                .setImageType(vk::ImageType::e2D)
                .setFormat(vkFormat)
                .setExtent(vk::Extent3D(width, height, 1))
                .setMipLevels(mipLevels)
                .setArrayLayers(1)
                .setSamples(vk::SampleCountFlagBits::e1)
                .setTiling(vk::ImageTiling::eOptimal)
                .setUsage(vk::ImageUsageFlagBits::eTransferDst |
                          vk::ImageUsageFlagBits::eSampled)
                .setSharingMode(vk::SharingMode::eExclusive)
                .setInitialLayout(vk::ImageLayout::eUndefined));

        const auto created =
            i.device->GetAllocator()->CreateImage(rawInfo, 0.5f);
        const auto image = vk::Image(static_cast<VkImage>(created.image));

        const auto viewInfo =
            vk::ImageViewCreateInfo()
                .setImage(image)
                .setViewType(vk::ImageViewType::e2D)
                .setFormat(vkFormat)
                .setSubresourceRange(
                    vk::ImageSubresourceRange()
                        .setAspectMask(vk::ImageAspectFlagBits::eColor)
                        .setBaseMipLevel(0)
                        .setLevelCount(mipLevels)
                        .setBaseArrayLayer(0)
                        .setLayerCount(1));
        const auto view = i.device->Get().createImageView(viewInfo);

        const auto texelImage = skr::MakeArc<Image>(
            i.device, image, view, created.allocation, vkFormat, mipLevels);

        // Sampling a level requires ShaderReadOnly layout, so every level
        // starts there even though its contents are still undefined.
        {
            std::scoped_lock uploadGuard(i.uploadMutex);
            i.runTransferAndWait([&](vk::CommandBuffer cb) {
                const auto barrier =
                    vk::ImageMemoryBarrier()
                        .setSrcAccessMask(vk::AccessFlagBits::eNone)
                        .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                        .setOldLayout(vk::ImageLayout::eUndefined)
                        .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                        .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setImage(image)
                        .setSubresourceRange(
                            vk::ImageSubresourceRange()
                                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                                .setBaseMipLevel(0)
                                .setLevelCount(mipLevels)
                                .setBaseArrayLayer(0)
                                .setLayerCount(1));
                cb.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                   vk::PipelineStageFlagBits::eAllCommands, {},
                                   0, nullptr, 0, nullptr, 1, &barrier);
            });
        }

        const auto sampler = i.makeSampler(mipLevels);

        TextureHandle handle;
        {
            std::lock_guard guard(i.lock);
            i.reclaimSlots();
            handle = i.insertOwned(Texture {
                .image        = texelImage,
                .sampler      = sampler,
                .width        = width,
                .height       = height,
                .external     = false,
                .externalView = {},
                .streamed     = true,
                .format       = format,
                .gpuBytes     = mipChainBytes(format, width, height, mipLevels),
            });
        }
        i.logger->LogTrace("TexturePool::CreateTexture id={} {}x{} mips={}",
                           handle.Index(), width, height, mipLevels);
        return handle;
    }

    UploadTicket TexturePool::UploadMipAsync(
        const TextureHandle id, const std::uint32_t level, const void* data,
        const std::size_t size)
    {
        auto& i = *mImpl;

        skr::Arc<Image> image;
        std::uint32_t   width  = 0;
        std::uint32_t   height = 0;
        TextureFormat   format {};
        {
            std::lock_guard guard(i.lock);
            const auto*     texture = i.textures.Find(id);
            if (texture == nullptr || !texture->streamed || texture->external ||
                level >= texture->image->GetMipLevels())
                return UploadTicket {};

            image  = texture->image;
            width  = texture->width;
            height = texture->height;
            format = texture->format;
        }

        const auto levelWidth  = std::max(1u, width >> level);
        const auto levelHeight = std::max(1u, height >> level);
        if (data == nullptr ||
            size != MipByteSize(format, levelWidth, levelHeight))
            return UploadTicket {};

        std::scoped_lock uploadGuard(i.uploadMutex);
        i.pumpUploads();

        // The source is copied here, so the caller's buffer is free on return.
        const auto staging = i.acquireStaging(static_cast<std::uint32_t>(size));
        i.stagingSlots[staging].buffer->Copy(data, size);

        const auto stagingBuffer = i.stagingSlots[staging].buffer->Get();
        const auto vkImage       = image->GetImage();
        const auto subresource =
            vk::ImageSubresourceRange()
                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                .setBaseMipLevel(level)
                .setLevelCount(1)
                .setBaseArrayLayer(0)
                .setLayerCount(1);

        const auto state =
            i.beginTransfer(staging, image, [&](vk::CommandBuffer cb) {
                const auto toTransfer =
                    vk::ImageMemoryBarrier()
                        .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                        .setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
                        .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                        .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
                        .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setImage(vkImage)
                        .setSubresourceRange(subresource);
                cb.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
                                   vk::PipelineStageFlagBits::eTransfer, {}, 0,
                                   nullptr, 0, nullptr, 1, &toTransfer);

                const auto region =
                    vk::BufferImageCopy()
                        .setBufferOffset(0)
                        .setBufferRowLength(0)
                        .setBufferImageHeight(0)
                        .setImageSubresource(
                            vk::ImageSubresourceLayers()
                                .setAspectMask(vk::ImageAspectFlagBits::eColor)
                                .setMipLevel(level)
                                .setBaseArrayLayer(0)
                                .setLayerCount(1))
                        .setImageOffset(vk::Offset3D(0, 0, 0))
                        .setImageExtent(
                            vk::Extent3D(levelWidth, levelHeight, 1));
                cb.copyBufferToImage(
                    stagingBuffer, vkImage,
                    vk::ImageLayout::eTransferDstOptimal, 1, &region);

                const auto toShaderRead =
                    vk::ImageMemoryBarrier()
                        .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                        .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                        .setOldLayout(vk::ImageLayout::eTransferDstOptimal)
                        .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                        .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setImage(vkImage)
                        .setSubresourceRange(subresource);
                cb.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                   vk::PipelineStageFlagBits::eAllCommands, {},
                                   0, nullptr, 0, nullptr, 1, &toShaderRead);
            });

        i.logger->LogTrace(
            "TexturePool::UploadMipAsync id={} level={} bytes={}", id.Index(),
            level, size);
        return UploadTicket(state);
    }

    bool TexturePool::UploadMip(const TextureHandle id,
                                const std::uint32_t level, const void* data,
                                const std::size_t size)
    {
        const auto ticket = UploadMipAsync(id, level, data, size);
        if (ticket.Status() == UploadStatus::Failed)
            return false;
        ticket.Wait();
        return ticket.Status() == UploadStatus::Ready;
    }

    TextureHandle TexturePool::RegisterExternalImage(
        void* imageView, void* sampler, std::uint32_t width,
        std::uint32_t height)
    {
        auto& i = *mImpl;
        i.logger->Assert(imageView != nullptr && sampler != nullptr,
                         "RegisterExternalImage null view/sampler");
        i.logger->Assert(width > 0 && height > 0, "Invalid dimensions");

        const auto view = static_cast<vk::ImageView>(
            reinterpret_cast<VkImageView>(imageView));
        const auto samp =
            static_cast<vk::Sampler>(reinterpret_cast<VkSampler>(sampler));

        TextureHandle handle;
        {
            std::lock_guard guard(i.lock);
            i.reclaimSlots();
            handle = i.textures.Insert(Texture {
                .image        = {},
                .sampler      = samp,
                .width        = width,
                .height       = height,
                .external     = true,
                .externalView = view,
            });
            i.materialsRes->WriteBindlessTexture(
                MaterialDescriptorResources::TextureHeapIndex(handle.Index()),
                view, samp);
        }
        i.logger->LogTrace("TexturePool::RegisterExternalImage id={} {}x{}",
                           handle.Index(), width, height);
        return handle;
    }

    void TexturePool::UnregisterExternal(const TextureHandle id)
    {
        auto& i = *mImpl;
        {
            std::lock_guard guard(i.lock);
            const auto*     texture = i.textures.Find(id);
            if (texture == nullptr || !texture->external)
                return;

            i.textures.Release(id);
        }
        i.retireSlot(id, {}, {});
        i.logger->LogTrace("TexturePool::UnregisterExternal id={}", id.Index());
    }

    std::size_t TexturePool::Impl::acquireStaging(const std::uint32_t size)
    {
        for (std::size_t index = 0; index < stagingSlots.size(); ++index)
        {
            auto& slot = stagingSlots[index];
            if (!slot.busy && slot.buffer->GetSize() >= size)
            {
                slot.busy = true;
                return index;
            }
        }

        stagingSlots.push_back(StagingSlot { createStagingBuffer(size), true });
        return stagingSlots.size() - 1;
    }

    void TexturePool::Impl::releaseStaging(const std::size_t index)
    {
        stagingSlots[index].busy = false;
    }

    void TexturePool::Impl::pumpUploads()
    {
        std::erase_if(inFlight, [&](InFlightUpload& upload) {
            const auto status =
                device->Get().getFenceStatus(upload.ticket->fence);
            if (status == vk::Result::eNotReady)
                return false;

            // Finished (or device lost): nothing on the GPU refers to these.
            transferPool->FreeCommandBuffer(upload.commandBuffer);
            if (upload.staging != kNoStaging)
                releaseStaging(upload.staging);
            return true;
        });
    }

    skr::Arc<Buffer> TexturePool::Impl::createStagingBuffer(std::uint32_t size)
    {
        const auto bufferSize = (size / MegaBytes + 4) * MegaBytes;

        auto stagingBuffer =
            BufferBuilder(device)
                .SetSize(bufferSize)
                .SetUsage(BufferUsage::Staging)
                .Build();

        return stagingBuffer;
    }

    void TexturePool::Impl::retireSlot(const TextureHandle id,
                                       skr::Arc<Image>     released,
                                       const vk::Sampler   ownedSampler)
    {
        const auto materials = materialsRes;
        const auto heapIndex =
            MaterialDescriptorResources::TextureHeapIndex(id.Index());
        const auto       fallbackView    = materials->GetFallbackImageView();
        const auto       fallbackSampler = materials->GetFallbackSampler();
        const vk::Device vkDevice        = device->Get();
        const auto       queue           = recycled;
        const auto       index           = id.Index();

        device->Retire([materials, heapIndex, fallbackView, fallbackSampler,
                        vkDevice, queue, index, image = std::move(released),
                        ownedSampler]() mutable {
            materials->WriteBindlessTexture(
                heapIndex, fallbackView, fallbackSampler);
            image.reset();
            if (ownedSampler)
                vkDevice.destroySampler(ownedSampler);
            queue->Push(index);
        });
    }

    void TexturePool::SetDebugName(const TextureHandle    id,
                                   const std::string_view name)
    {
        auto& i = *mImpl;
        if (!i.device->ObjectNamesEnabled())
            return;

        std::lock_guard guard(i.lock);
        auto*           texture = i.textures.Find(id);
        if (texture == nullptr || texture->external || !texture->image)
            return;

        i.device->SetObjectName(texture->image->GetImage(), name);
        i.device->SetObjectName(texture->image->GetImageView(), name);
    }

    vk::Sampler TexturePool::Impl::makeSampler(
        const std::uint32_t mipLevels) const
    {
        const auto samplerCreateInfo =
            vk::SamplerCreateInfo()
                .setMagFilter(vk::Filter::eLinear)
                .setMinFilter(vk::Filter::eLinear)
                .setAddressModeU(vk::SamplerAddressMode::eRepeat)
                .setAddressModeV(vk::SamplerAddressMode::eRepeat)
                .setAddressModeW(vk::SamplerAddressMode::eRepeat)
                .setBorderColor(vk::BorderColor::eIntOpaqueBlack)
                .setUnnormalizedCoordinates(false)
                .setMipmapMode(vk::SamplerMipmapMode::eLinear)
                .setMipLodBias(0.0f)
                .setMinLod(0.0f)
                .setMaxLod(static_cast<float>(mipLevels))
                .setAnisotropyEnable(anisotropy > 1.0f)
                .setMaxAnisotropy(anisotropy);

        return device->Get().createSampler(samplerCreateInfo);
    }

    skr::Arc<detail::UploadTicketState> TexturePool::Impl::beginTransfer(
        const std::size_t staging, skr::Arc<Image> keepAlive,
        const std::function<void(vk::CommandBuffer)>& record)
    {
        pumpUploads();

        auto state    = skr::MakeArc<detail::UploadTicketState>();
        state->device = device;
        const auto cb = transferPool->CreateCommandBuffer();
        try
        {
            constexpr auto beginInfo = vk::CommandBufferBeginInfo().setFlags(
                vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
            cb.begin(beginInfo);
            record(cb);
            cb.end();

            state->fence = device->Get().createFence({});

            // Serialize with the previous transfer submit (GPU-side order).
            const std::uint64_t value     = transferSubmitted + 1;
            const std::uint64_t waitValue = transferSubmitted;
            const auto          waitStage =
                vk::PipelineStageFlags(vk::PipelineStageFlagBits::eAllCommands);
            auto timelineInfo =
                vk::TimelineSemaphoreSubmitInfo()
                    .setWaitSemaphoreValueCount(waitValue > 0 ? 1u : 0u)
                    .setPWaitSemaphoreValues(&waitValue)
                    .setSignalSemaphoreValueCount(1)
                    .setPSignalSemaphoreValues(&value);
            const auto timeline = transferTimeline;
            const auto submitInfo =
                vk::SubmitInfo()
                    .setWaitSemaphoreCount(waitValue > 0 ? 1u : 0u)
                    .setPWaitSemaphores(&timeline)
                    .setPWaitDstStageMask(&waitStage)
                    .setCommandBufferCount(1)
                    .setPCommandBuffers(&cb)
                    .setSignalSemaphoreCount(1)
                    .setPSignalSemaphores(&timeline)
                    .setPNext(&timelineInfo);
            if (device->Submit(device->GetTransferQueue(), submitInfo,
                               state->fence) != vk::Result::eSuccess)
                throw std::runtime_error("TexturePool: transfer submit failed");
            transferSubmitted = value;
        }
        catch (...)
        {
            transferPool->FreeCommandBuffer(cb);
            if (staging != kNoStaging)
                releaseStaging(staging);
            logger->LogWarning("TexturePool: transfer submit failed");
            return {};
        }

        inFlight.push_back(
            InFlightUpload { state, std::move(keepAlive), staging, cb });
        return state;
    }

    void TexturePool::Impl::runTransferAndWait(
        const std::function<void(vk::CommandBuffer)>& record)
    {
        const auto state = beginTransfer(kNoStaging, {}, record);
        if (!state)
            throw std::runtime_error("TexturePool: transfer submit failed");

        const auto waitResult =
            device->Get().waitForFences(1, &state->fence, VK_TRUE, UINT64_MAX);
        if (waitResult != vk::Result::eSuccess)
            throw std::runtime_error("TexturePool: transfer wait failed");
        if (device->Get().getFenceStatus(state->fence) != vk::Result::eSuccess)
            throw std::runtime_error("TexturePool: transfer did not complete");
    }

    TextureHandle TexturePool::Impl::insertOwned(Texture texture)
    {
        const auto    view    = texture.image->GetImageView();
        const auto    sampler = texture.sampler;
        TextureHandle handle;
        try
        {
            handle = textures.Insert(std::move(texture));
        }
        catch (...)
        {
            // Never used by the GPU, so it can be destroyed right away.
            device->Get().destroySampler(sampler);
            throw;
        }

        materialsRes->WriteBindlessTexture(
            MaterialDescriptorResources::TextureHeapIndex(handle.Index()), view,
            sampler);
        return handle;
    }

    bool TexturePool::Contains(const TextureHandle id) const
    {
        std::lock_guard guard(mImpl->lock);
        return mImpl->textures.Contains(id);
    }

    std::optional<TextureFormat> TexturePool::GetFormat(
        const TextureHandle id) const
    {
        std::lock_guard guard(mImpl->lock);
        const auto*     texture = mImpl->textures.Find(id);
        if (texture == nullptr || texture->external)
            return std::nullopt;
        return texture->format;
    }

    std::optional<TextureView> TexturePool::GetView(
        const TextureHandle id) const
    {
        auto&           i = *mImpl;
        std::lock_guard guard(i.lock);
        const auto*     texture = i.textures.Find(id);
        if (texture == nullptr)
            return std::nullopt;

        const auto view =
            texture->external
                ? static_cast<VkImageView>(texture->externalView)
                : static_cast<VkImageView>(texture->image->GetImageView());

        return TextureView {
            .imageView = reinterpret_cast<void*>(view),
            .sampler   = reinterpret_cast<void*>(
                static_cast<VkSampler>(texture->sampler)),
            .width  = texture->width,
            .height = texture->height,
        };
    }

    PoolStats TexturePool::GetStats() const
    {
        auto&           i = *mImpl;
        std::lock_guard guard(i.lock);
        PoolStats stats { .live = i.textures.Size(),
                          .capacity =
                              static_cast<std::uint32_t>(kTextureSlotCapacity),
                          .gpuBytes = 0 };
        i.textures.ForEach([&](TextureHandle, const Texture& texture) {
            stats.gpuBytes += texture.gpuBytes;
        });
        return stats;
    }

    std::uint64_t TexturePool::GetStagingBytes() const
    {
        std::lock_guard<std::mutex> guard(mImpl->uploadMutex);
        std::uint64_t               total = 0;
        for (const auto& slot : mImpl->stagingSlots)
        {
            if (slot.buffer)
                total += slot.buffer->GetSize();
        }
        return total;
    }

    GpuMemoryBudget TexturePool::GetGpuMemoryBudget() const
    {
        return mImpl->device->GetAllocator()->QueryDeviceLocalBudget();
    }

    void TexturePool::SetMemoryPressureCallback(
        std::function<void(const GpuMemoryBudget&)> callback,
        const double                                threshold)
    {
        mImpl->pressureCallback  = std::move(callback);
        mImpl->pressureThreshold = threshold;
        mImpl->pressureAbove     = false;
    }

    GpuMemoryBudget TexturePool::PollMemoryPressure()
    {
        const auto budget = GetGpuMemoryBudget();
        const bool above  = budget.Ratio() >= mImpl->pressureThreshold;
        if (above && !mImpl->pressureAbove && mImpl->pressureCallback)
            mImpl->pressureCallback(budget);
        mImpl->pressureAbove = above;
        return budget;
    }

    void TexturePool::Destroy(const TextureHandle id)
    {
        auto& i = *mImpl;

        skr::Arc<Image> imageToFree;
        vk::Sampler     samplerToFree {};
        bool            wasExternal = false;
        {
            std::lock_guard guard(i.lock);
            const auto*     texture = i.textures.Find(id);
            if (texture == nullptr)
                return;

            wasExternal = texture->external;
            if (!wasExternal)
            {
                imageToFree   = texture->image;
                samplerToFree = texture->sampler;
            }
            i.textures.Release(id);
        }

        i.retireSlot(id, std::move(imageToFree), samplerToFree);

        if (wasExternal)
            i.logger->LogTrace("TexturePool::Destroy external id={}",
                               id.Index());
        else
            i.logger->LogTrace("TexturePool::Destroy id={}", id.Index());
    }
} // namespace FREYA_NAMESPACE
