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
#include "Freya/Containers/SparseSet.hpp" // src/Freya/Containers (internal)
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/TransferCommandPool.hpp"

#include <vulkan/vulkan.hpp>

#include <mutex>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    constexpr auto MegaBytes = 1024 * 1024;

    /// Ids grow monotonically (no reuse yet), so the bindless heap can run
    /// out for the lifetime of the pool. Fail loudly in every build type
    /// rather than returning a handle whose descriptor write was dropped.
    /// Caller must hold `lock`.
    void RequireBindlessSlot(const std::uint32_t textureId)
    {
        if (MaterialDescriptorResources::TextureHeapIndex(textureId) >=
            kMaxBindlessTextures)
        {
            throw std::runtime_error(
                "TexturePool: bindless texture heap exhausted (capacity " +
                std::to_string(kMaxBindlessTextures) + ")");
        }
    }

    struct TexturePool::Impl
    {
        skr::Arc<skr::Logger<TexturePool>>    logger;
        skr::Arc<skr::ServiceProvider>        serviceProvider;
        skr::Arc<Device>                      device;
        skr::Arc<TransferCommandPool>         transferPool;
        skr::Arc<MaterialDescriptorResources> materialsRes;
        std::vector<skr::Arc<Buffer>>         stagingBuffers;
        SparseSet<Texture>                    textures { 4096 };
        // Guards the texture table, nextId and bindless writes. Never held
        // across a GPU wait.
        mutable SpinLock lock;
        // Serializes GPU uploads: staging buffers and the transfer command
        // pool are not safe to share between concurrent uploads. Held across
        // the GPU wait, so it is a mutex, never a spin lock. Always taken
        // before `lock`, never while `lock` is held.
        std::mutex    uploadMutex;
        std::uint32_t nextId = 0;

        skr::Arc<Buffer> queryStagingBuffer(std::uint32_t size);
        skr::Arc<Buffer> createStagingBuffer(std::uint32_t size);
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
        stbi_set_flip_vertically_on_load(true);
    }

    TexturePool::~TexturePool()
    {
        if (!mImpl || !mImpl->device)
            return;

        mImpl->device->WaitIdle();
        for (const auto& texture : mImpl->textures.getDense())
        {
            if (texture.external)
                continue;

            const_cast<Texture&>(texture).image.reset();

            if (texture.sampler)
                mImpl->device->Get().destroySampler(texture.sampler);
        }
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

        SpinLockGuard guard(i.lock);
        RequireBindlessSlot(i.nextId);
        const auto newId   = i.nextId++;
        const auto texture = Texture {
            .image        = image,
            .sampler      = sampler,
            .width        = width,
            .height       = height,
            .id           = newId,
            .external     = false,
            .externalView = {},
        };

        i.textures.insert(texture);

        i.materialsRes->WriteBindlessTexture(
            MaterialDescriptorResources::TextureHeapIndex(texture.id),
            texture.image->GetImageView(), texture.sampler);

        return TextureHandle { texture.id };
    }

    TextureHandle TexturePool::RegisterExternalImage(void*         imageView,
                                                     void*         sampler,
                                                     std::uint32_t width,
                                                     std::uint32_t height)
    {
        SpinLockGuard guard(mImpl->lock);
        auto&         i = *mImpl;
        i.logger->Assert(imageView != nullptr && sampler != nullptr,
                         "RegisterExternalImage null view/sampler");
        i.logger->Assert(width > 0 && height > 0, "Invalid dimensions");

        const auto view = static_cast<vk::ImageView>(
            reinterpret_cast<VkImageView>(imageView));
        const auto samp =
            static_cast<vk::Sampler>(reinterpret_cast<VkSampler>(sampler));

        RequireBindlessSlot(i.nextId);
        const auto newId   = i.nextId++;
        const auto texture = Texture {
            .image        = {},
            .sampler      = samp,
            .width        = width,
            .height       = height,
            .id           = newId,
            .external     = true,
            .externalView = view,
        };

        i.textures.insert(texture);
        i.materialsRes->WriteBindlessTexture(
            MaterialDescriptorResources::TextureHeapIndex(texture.id), view,
            samp);
        i.logger->LogTrace("TexturePool::RegisterExternalImage id={} {}x{}",
                           texture.id, width, height);
        return TextureHandle { texture.id };
    }

    void TexturePool::UnregisterExternal(const TextureHandle id)
    {
        auto& i = *mImpl;
        {
            SpinLockGuard guard(mImpl->lock);
            auto*         texture = i.textures.find(id.Id());
            if (!id.IsValid() || texture == nullptr)
                return;
            if (!texture->external)
                return;

            // Deferred like Destroy: frames in flight may still sample it.
            const auto materials = i.materialsRes;
            const auto heapIndex =
                MaterialDescriptorResources::TextureHeapIndex(id.Id());
            const auto fallbackView    = materials->GetFallbackImageView();
            const auto fallbackSampler = materials->GetFallbackSampler();
            i.device->Retire(
                [materials, heapIndex, fallbackView, fallbackSampler] {
                    materials->WriteBindlessTexture(
                        heapIndex, fallbackView, fallbackSampler);
                });

            i.textures.remove(Texture {
                .image        = {},
                .sampler      = {},
                .width        = 0,
                .height       = 0,
                .id           = id.Id(),
                .external     = true,
                .externalView = {},
            });
        }
        i.logger->LogTrace("TexturePool::UnregisterExternal id={}", id.Id());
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

    bool TexturePool::Contains(const TextureHandle id) const
    {
        SpinLockGuard guard(mImpl->lock);
        return id.IsValid() && mImpl->textures.contains(id.Id());
    }

    void TexturePool::Destroy(const TextureHandle id)
    {
        auto& i = *mImpl;
        if (!id.IsValid())
            return;

        skr::Arc<Image> imageToFree;
        vk::Sampler     samplerToFree {};
        bool            wasExternal = false;
        {
            SpinLockGuard guard(mImpl->lock);
            auto*         texture = i.textures.find(id.Id());
            if (texture == nullptr)
                return;

            wasExternal = texture->external;
            if (wasExternal)
            {
                i.textures.remove(Texture {
                    .image        = {},
                    .sampler      = {},
                    .width        = 0,
                    .height       = 0,
                    .id           = id.Id(),
                    .external     = true,
                    .externalView = {},
                });
            }
            else
            {
                imageToFree   = texture->image;
                samplerToFree = texture->sampler;
                i.textures.remove(Texture {
                    .image        = {},
                    .sampler      = {},
                    .width        = 0,
                    .height       = 0,
                    .id           = id.Id(),
                    .external     = false,
                    .externalView = {},
                });
            }
        }

        // In-flight frames may still sample the slot and the GPU objects.
        // Reset the slot to the fallback and release everything only after
        // the device retires the work that could reference them.
        const auto materials = i.materialsRes;
        const auto heapIndex =
            MaterialDescriptorResources::TextureHeapIndex(id.Id());
        const auto       fallbackView    = materials->GetFallbackImageView();
        const auto       fallbackSampler = materials->GetFallbackSampler();
        const vk::Device device          = i.device->Get();
        const bool       owned           = !wasExternal;
        i.device->Retire(
            [materials, heapIndex, fallbackView, fallbackSampler, device,
             image = std::move(imageToFree), samplerToFree, owned]() mutable {
                materials->WriteBindlessTexture(
                    heapIndex, fallbackView, fallbackSampler);
                image.reset();
                if (owned && samplerToFree)
                    device.destroySampler(samplerToFree);
            });

        if (wasExternal)
            i.logger->LogTrace("TexturePool::Destroy external id={}", id.Id());
        else
            i.logger->LogTrace("TexturePool::Destroy id={}", id.Id());
    }
} // namespace FREYA_NAMESPACE
