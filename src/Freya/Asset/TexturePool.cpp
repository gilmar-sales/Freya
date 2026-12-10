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
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Containers/SlotMap.hpp" // src/Freya/Containers (internal)
#include "Freya/Containers/SlotRecycleQueue.hpp" // src/Freya/Containers
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/TransferCommandPool.hpp"

#include <vulkan/vulkan.hpp>

#include <mutex>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr auto MegaBytes = 1024 * 1024;

        // Heap slots 0 and 1 hold the white and black fallbacks; texture slot
        // i lives at heap index i + 2 (see TextureHeapIndex).
        constexpr std::uint32_t kTextureSlotCapacity = kMaxBindlessTextures - 2;
    } // namespace

    struct TexturePool::Impl
    {
        skr::Arc<skr::Logger<TexturePool>>    logger;
        skr::Arc<skr::ServiceProvider>        serviceProvider;
        skr::Arc<Device>                      device;
        skr::Arc<TransferCommandPool>         transferPool;
        skr::Arc<MaterialDescriptorResources> materialsRes;
        std::vector<skr::Arc<Buffer>>         stagingBuffers;

        // Guards `textures`, `recycled` draining and bindless writes. Never
        // held across a GPU wait.
        mutable SpinLock                lock;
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

        skr::Arc<Buffer> queryStagingBuffer(std::uint32_t size);
        skr::Arc<Buffer> createStagingBuffer(std::uint32_t size);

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
        mImpl->device          = serviceProvider->GetService<Device>();
        mImpl->transferPool =
            serviceProvider->GetService<TransferCommandPool>();
        mImpl->materialsRes =
            serviceProvider->GetService<MaterialDescriptorResources>();
        mImpl->logger = serviceProvider->GetService<skr::Logger<TexturePool>>();
        mImpl->recycled = skr::MakeArc<SlotRecycleQueue>();
        stbi_set_flip_vertically_on_load(true);
    }

    TexturePool::~TexturePool()
    {
        if (!mImpl || !mImpl->device)
            return;

        mImpl->device->WaitIdle();
        mImpl->textures.ForEach([&](TextureHandle, Texture& texture) {
            if (texture.external)
                return;

            texture.image.reset();

            if (texture.sampler)
                mImpl->device->Get().destroySampler(texture.sampler);
        });
    }

    std::optional<TextureHandle> TexturePool::CreateTextureFromFile(
        std::string path)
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
            static_cast<std::uint32_t>(height), STBI_rgb_alpha);

        stbi_image_free(imageData);
        return id;
    }

    TextureHandle TexturePool::CreateTextureFromMemory(
        const void* pixels, std::uint32_t width, std::uint32_t height,
        std::uint32_t channels, std::uint32_t mipLevelCount)
    {
        auto& i = *mImpl;
        i.logger->LogTrace("TexturePool::CreateTextureFromMemory:");
        i.logger->LogTrace("\tSize: {}x{} channels={}", width, height,
                           channels);
        i.logger->Assert(pixels != nullptr, "\tNull pixel data.");
        i.logger->Assert(width > 0 && height > 0, "\tInvalid dimensions.");
        i.logger->Assert(channels > 0, "\tInvalid channel count.");

        // GPU upload (staging copy + SubmitAndWait) runs outside `lock`.
        const auto image = [&i, pixels, width, height, channels,
                            mipLevelCount] {
            std::scoped_lock uploadGuard(i.uploadMutex);

            const auto stagingBuffer =
                i.queryStagingBuffer(width * height * channels);

            auto builder =
                i.serviceProvider->GetService<ImageBuilder>()
                    ->SetUsage(ImageUsage::Texture)
                    .SetWidth(width)
                    .SetHeight(height)
                    .SetChannels(channels)
                    .SetStagingBuffer(stagingBuffer)
                    .SetData(const_cast<void*>(pixels));
            if (mipLevelCount > 0)
                builder.SetMipLevels(mipLevelCount);

            return builder.Build();
        }();
        const auto mipLevels = image->GetMipLevels();
        const auto view      = image->GetImageView();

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
                .setAnisotropyEnable(true)
                .setMaxAnisotropy(16);

        const auto sampler = i.device->Get().createSampler(samplerCreateInfo);

        TextureHandle handle;
        {
            SpinLockGuard guard(i.lock);
            i.reclaimSlots();
            try
            {
                handle = i.textures.Insert(Texture {
                    .image        = image,
                    .sampler      = sampler,
                    .width        = width,
                    .height       = height,
                    .external     = false,
                    .externalView = {},
                });
            }
            catch (...)
            {
                // Never used by the GPU, so it can be destroyed right away.
                i.device->Get().destroySampler(sampler);
                throw;
            }

            i.materialsRes->WriteBindlessTexture(
                MaterialDescriptorResources::TextureHeapIndex(handle.Index()),
                view, sampler);
        }
        i.logger->LogTrace("TexturePool::CreateTextureFromMemory id={}",
                           handle.Index());
        return handle;
    }

    TextureHandle TexturePool::RegisterExternalImage(void*         imageView,
                                                     void*         sampler,
                                                     std::uint32_t width,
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
            SpinLockGuard guard(i.lock);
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
            SpinLockGuard guard(i.lock);
            const auto*   texture = i.textures.Find(id);
            if (texture == nullptr || !texture->external)
                return;

            i.textures.Release(id);
        }
        i.retireSlot(id, {}, {});
        i.logger->LogTrace("TexturePool::UnregisterExternal id={}", id.Index());
    }

    skr::Arc<Buffer> TexturePool::Impl::queryStagingBuffer(std::uint32_t size)
    {
        for (auto stagingBuffer : stagingBuffers)
        {
            if (stagingBuffer->GetSize() >= size)
                return stagingBuffer;
        }

        return createStagingBuffer(size);
    }

    skr::Arc<Buffer> TexturePool::Impl::createStagingBuffer(std::uint32_t size)
    {
        const auto bufferSize = (size / MegaBytes + 4) * MegaBytes;

        auto stagingBuffer =
            BufferBuilder(device)
                .SetSize(bufferSize)
                .SetUsage(BufferUsage::Staging)
                .Build();

        stagingBuffers.push_back(stagingBuffer);
        return stagingBuffer;
    }

    void TexturePool::Impl::retireSlot(const TextureHandle id,
                                       skr::Arc<Image>
                                                         released,
                                       const vk::Sampler ownedSampler)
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

        SpinLockGuard guard(i.lock);
        auto*         texture = i.textures.Find(id);
        if (texture == nullptr || texture->external || !texture->image)
            return;

        i.device->SetObjectName(texture->image->GetImage(), name);
        i.device->SetObjectName(texture->image->GetImageView(), name);
    }

    bool TexturePool::Contains(const TextureHandle id) const
    {
        SpinLockGuard guard(mImpl->lock);
        return mImpl->textures.Contains(id);
    }

    void TexturePool::Destroy(const TextureHandle id)
    {
        auto& i = *mImpl;

        skr::Arc<Image> imageToFree;
        vk::Sampler     samplerToFree {};
        bool            wasExternal = false;
        {
            SpinLockGuard guard(i.lock);
            const auto*   texture = i.textures.Find(id);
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
