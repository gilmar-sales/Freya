#pragma once

#include "Freya/Export.hpp"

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
    class MaterialBuilder;

    class FRA_API MaterialPool
    {
      public:
        struct Impl;

        MaterialPool(const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~MaterialPool();

        /**
         * @brief Creates a material from up to six texture files.
         *
         * Files map to albedo, normal, roughness, emissive, metalness and
         * occlusion, in that order. Missing entries are skipped.
         */
        MaterialHandle CreateFromTextureFiles(
            std::vector<std::string> texturesPath);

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

        /**
         * @brief Sets a value every material can read in a custom technique.
         *
         * Zero until set. Indices at or above kMaterialGlobalParams are
         * ignored.
         */
        void SetGlobalParam(std::uint32_t index, const Vec4& value);

      private:
        friend class MaterialBuilder;

        /// Creates a material from the builder's fields.
        MaterialHandle Create(const MaterialBuilder& builder);

        /// Overwrites a live material. Returns false when the handle is stale.
        bool Update(MaterialHandle id, const MaterialBuilder& builder);

        /// Copies a live material's fields into `builder`.
        bool Read(MaterialHandle id, MaterialBuilder& builder) const;

        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
