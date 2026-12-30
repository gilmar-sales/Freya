#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/AssetStats.hpp"
#include "Freya/Asset/TextureFormat.hpp"
#include "Freya/Asset/UploadTicket.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Opaque view of a live texture for external consumers (ImGui,
     * custom passes). Valid only while the handle is live; the pool does not
     * extend the lifetime of the returned objects.
     */
    struct TextureView
    {
        void*         imageView = nullptr; ///< VkImageView, sampled-ready
        void*         sampler   = nullptr; ///< VkSampler
        std::uint32_t width     = 0;
        std::uint32_t height    = 0;
    };

    class FRA_API TexturePool
    {
      public:
        TexturePool(const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~TexturePool();

        /** @return texture handle, or nullopt when the file is
         * missing/unreadable.
         */
        std::optional<TextureHandle> CreateTextureFromFile(
            std::string       path,
            TextureColorSpace colorSpace = TextureColorSpace::Linear);

        /**
         * @brief Create a texture from tightly packed 8-bit texels.
         *
         * @param channels 1 (R8), 3 or 4 (RGBA8). RGB is expanded to RGBA
         *                 with opaque alpha. Other counts are rejected.
         * @param colorSpace Srgb for albedo and emissive maps; ignored for
         *                   one channel. Sampled texels then arrive linear.
         */
        TextureHandle CreateTextureFromMemory(
            const void* pixels, std::uint32_t width, std::uint32_t height,
            std::uint32_t channels = 4, std::uint32_t mipLevels = 0,
            TextureColorSpace colorSpace = TextureColorSpace::Linear);

        /**
         * @brief Decode an encoded image (PNG, JPEG, ...) held in memory and
         * create a texture from it. Nothing is read from disk.
         *
         * @return nullopt when the bytes are not a supported image.
         */
        std::optional<TextureHandle> CreateTextureFromEncodedMemory(
            std::span<const std::byte> encoded,
            TextureColorSpace          colorSpace = TextureColorSpace::Linear);

        /**
         * @brief Create an empty texture whose mip levels are filled by
         * UploadMip. Level contents are undefined until uploaded.
         *
         * @param mipLevels 1 up to the full chain for the base size. Partial
         *                  chains are allowed; levels beyond the chain do not
         *                  exist.
         * @return nullopt when the size or mip count is invalid, or the device
         *         cannot sample @p format (e.g. BC without the GPU feature).
         */
        std::optional<TextureHandle> CreateTexture(
            TextureFormat format, std::uint32_t width, std::uint32_t height,
            std::uint32_t mipLevels);

        /// True when CreateTexture can use @p format on this device.
        [[nodiscard]] bool SupportsFormat(TextureFormat format) const;

        /**
         * @brief Start an upload of one mip level and return without waiting
         * for the GPU.
         *
         * @p data is copied before this returns. Levels may arrive in any
         * order. @p data must hold exactly MipByteSize(format, level width,
         * level height) bytes, rows in block order. Thread-safe.
         *
         * The level is transitioned and overwritten, so do not upload a level
         * that frames in flight may still sample. Returns a Failed ticket for
         * unknown or non-streamed handles, a bad level, or a wrong size.
         */
        UploadTicket UploadMipAsync(TextureHandle id, std::uint32_t level,
                                    const void* data, std::size_t size);

        /**
         * @brief Upload one mip level and wait for the GPU to finish it.
         *
         * Same rules as UploadMipAsync.
         *
         * @return true when the level is uploaded.
         */
        bool UploadMip(TextureHandle id, std::uint32_t level, const void* data,
                       std::size_t size);

        /**
         * @brief Bind an existing sampled image into the bindless heap.
         *
         * Does not own @p imageView / @p sampler (e.g. RenderTarget color).
         * Thread-safe vs other TexturePool mutations.
         *
         * @param imageView Opaque vk::ImageView / VkImageView
         * @param sampler   Opaque vk::Sampler / VkSampler
         */
        TextureHandle RegisterExternalImage(void* imageView, void* sampler,
                                            std::uint32_t width,
                                            std::uint32_t height);

        /**
         * @brief Remove an external registration (does not destroy GPU
         * objects).
         */
        void UnregisterExternal(TextureHandle id);

        [[nodiscard]] bool Contains(TextureHandle id) const;

        /// Texel format of a live, owned texture. nullopt when @p id is null,
        /// stale or an external registration.
        [[nodiscard]] std::optional<TextureFormat> GetFormat(
            TextureHandle id) const;

        /**
         * @brief View and sampler of a live texture, for binding outside the
         * pool (e.g. ImGui_ImplVulkan_AddTexture).
         *
         * @return nullopt when @p id is null or stale (see Contains).
         */
        [[nodiscard]] std::optional<TextureView> GetView(
            TextureHandle id) const;

        /**
         * @brief Bindless heap slot for @p id (white=0, black=1, texture slot
         * i at i+2). Matches MaterialDescriptorResources::TextureHeapIndex.
         * Null handles map to the white fallback. The slot is reused after
         * Destroy, so only read it while the handle is live.
         */
        [[nodiscard]] static std::uint32_t BindlessIndex(TextureHandle id)
        {
            return id.IsValid() ? id.Index() + 2u : 0u;
        }

        void Destroy(TextureHandle id);

        /**
         * @brief Name the texture's GPU image and view for debuggers.
         *
         * No-op for external registrations, for null handles, and when the
         * device does not expose object names (validation layers off). An
         * empty name clears the name.
         */
        void SetDebugName(TextureHandle id, std::string_view name);

        /// Live texture count, slot limit and bytes of owned images. Walks
        /// the live textures, so keep it off per-draw paths.
        [[nodiscard]] PoolStats GetStats() const;

        /// Bytes of staging buffers held for uploads.
        [[nodiscard]] std::uint64_t GetStagingBytes() const;

        /// Device-local heap usage (VK_EXT_memory_budget when available).
        [[nodiscard]] GpuMemoryBudget GetGpuMemoryBudget() const;

        /// Sets the callback that PollMemoryPressure fires when
        /// usedBytes / budgetBytes rises to `threshold`. Replaces any earlier
        /// callback and re-arms the trigger.
        void SetMemoryPressureCallback(
            std::function<void(const GpuMemoryBudget&)> callback,
            double                                      threshold = 0.9);

        /// Samples the budget, fires the callback on the rising edge, and
        /// returns the sample. Call once per frame from the renderer thread.
        GpuMemoryBudget PollMemoryPressure();

      private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
