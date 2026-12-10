#pragma once

#include "Freya/Core/SpinLock.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace FREYA_NAMESPACE
{
    class TexturePool
    {
      public:
        TexturePool(const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~TexturePool();

        /** @return texture handle, or nullopt when the file is
         * missing/unreadable.
         */
        std::optional<TextureHandle> CreateTextureFromFile(std::string path);

        TextureHandle CreateTextureFromMemory(const void*   pixels,
                                              std::uint32_t width,
                                              std::uint32_t height,
                                              std::uint32_t channels  = 4,
                                              std::uint32_t mipLevels = 0);

        /**
         * @brief Bind an existing sampled image into the bindless heap.
         *
         * Does not own @p imageView / @p sampler (e.g. RenderTarget color).
         * Thread-safe vs other TexturePool mutations.
         *
         * @param imageView Opaque vk::ImageView / VkImageView
         * @param sampler   Opaque vk::Sampler / VkSampler
         */
        TextureHandle RegisterExternalImage(void*         imageView,
                                            void*         sampler,
                                            std::uint32_t width,
                                            std::uint32_t height);

        /**
         * @brief Remove an external registration (does not destroy GPU
         * objects).
         */
        void UnregisterExternal(TextureHandle id);

        [[nodiscard]] bool Contains(TextureHandle id) const;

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

      private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
