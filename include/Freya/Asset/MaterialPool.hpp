#pragma once

#include "Freya/Asset/AssetStats.hpp"
#include "Freya/Asset/Material.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace FREYA_NAMESPACE
{
    class TexturePool;

    class MaterialPool
    {
      public:
        struct Impl;

        MaterialPool(const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~MaterialPool();

        MaterialHandle CreateFromTextureFiles(
            std::vector<std::string> texturesPath);

        MaterialHandle Create(const MaterialCreateInfo& createInfo);

        void Update(MaterialHandle id, const MaterialCreateInfo& createInfo);

        [[nodiscard]] const MaterialCreateInfo& GetCreateInfo(
            MaterialHandle id) const;

        /**
         * @brief Compact technique/alpha for GPU instance packing.
         */
        [[nodiscard]] MaterialDrawInfo GetDrawInfo(MaterialHandle id) const;

        [[nodiscard]] bool Contains(MaterialHandle id) const;

        /// Live material count and slot limit. Material data lives in a
        /// shared table, so gpuBytes is 0.
        [[nodiscard]] PoolStats GetStats() const;

        void Destroy(MaterialHandle id);

        /**
         * @brief Name a material for diagnostics (log output).
         *
         * Materials share one GPU buffer, so there is no per-material GPU
         * object to name; the name stays on the CPU.
         */
        void SetDebugName(MaterialHandle id, std::string_view name);

      private:
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
