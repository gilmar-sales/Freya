#pragma once

#include "Freya/Export.hpp"
#include <algorithm>

#include "Freya/Asset/AssetFlags.hpp"
#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/Material.hpp"
#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/OpenPbr.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <Skirnir/Skirnir.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Fluent builder for materials in a MaterialPool.
     *
     * Unset fields keep their defaults. Texture slots left unset use white
     * or black fallbacks.
     *
     * - Build() creates a new material and returns its handle.
     * - Edit() starts from a live material, and Apply() writes the changes
     *   back to it.
     *
     * The builder can be reused for further Build() calls.
     *
     * @code
     * auto foliage = fra::MaterialBuilder(materialPool)
     *                    .SetAlbedo(albedoId)
     *                    .SetNormal(normalId)
     *                    .SetAlphaMode(fra::AlphaMode::Mask)
     *                    .SetAlphaCutoff(0.5f)
     *                    .SetDebugName("Foliage")
     *                    .Build();
     *
     * fra::MaterialBuilder::Edit(materialPool, foliage)
     *     .SetTechniqueId(techniqueId)
     *     .Apply();
     * @endcode
     */
    class FRA_API MaterialBuilder
    {
      public:
        /**
         * @brief Constructs a builder with default material fields.
         * @param pool Pool that receives the material
         */
        explicit MaterialBuilder(skr::Arc<MaterialPool> pool);

        /**
         * @brief Starts from an existing material's fields.
         *
         * If `material` is stale, the builder keeps the defaults and Apply()
         * returns false.
         * @param pool     Pool that owns the material
         * @param material Live material to copy
         * @return Builder targeting `material`
         */
        [[nodiscard]] static MaterialBuilder Edit(skr::Arc<MaterialPool> pool,
                                                  MaterialHandle material);

        /// @name Textures
        /// @{
        MaterialBuilder& SetAlbedo(std::optional<TextureHandle> texture)
        {
            mData.albedo = texture;
            return *this;
        }

        MaterialBuilder& SetNormal(std::optional<TextureHandle> texture)
        {
            mData.normal = texture;
            return *this;
        }

        MaterialBuilder& SetRoughness(std::optional<TextureHandle> texture)
        {
            mData.roughness = texture;
            return *this;
        }

        MaterialBuilder& SetEmissive(std::optional<TextureHandle> texture)
        {
            mData.emissive = texture;
            return *this;
        }

        MaterialBuilder& SetMetalness(std::optional<TextureHandle> texture)
        {
            mData.metalness = texture;
            return *this;
        }

        /// Sampled as .r, multiplies the transmission factor.
        MaterialBuilder& SetTransmissionTexture(
            std::optional<TextureHandle> texture)
        {
            mData.transmissionMap = texture;
            return *this;
        }

        /// Ambient occlusion, sampled as .r.
        MaterialBuilder& SetOcclusion(std::optional<TextureHandle> texture)
        {
            mData.occlusion = texture;
            return *this;
        }
        /// @}

        /// @name Factors (multiply the sampled values)
        /// @{
        MaterialBuilder& SetAlbedoFactor(const Vec4& factor)
        {
            mData.albedoFactor = factor;
            return *this;
        }

        MaterialBuilder& SetRoughnessFactor(float factor)
        {
            mData.roughnessFactor = factor;
            return *this;
        }

        /// Metalness and emissive factors count with or without a texture.
        /// Left unset they are 1 when the material has the matching map and
        /// 0 otherwise.
        MaterialBuilder& SetMetalnessFactor(float factor)
        {
            mData.metalnessFactor = factor;
            return *this;
        }

        MaterialBuilder& SetEmissiveFactor(const Vec3& factor)
        {
            mData.emissiveFactor = factor;
            return *this;
        }

        /// Constant AO written to the G-buffer.
        MaterialBuilder& SetAoFactor(float factor)
        {
            mData.aoFactor = factor;
            return *this;
        }
        /// @}

        /// @name Coverage and optics
        /// @{
        /// Mask discard threshold; ignored unless the mode is Mask.
        MaterialBuilder& SetAlphaCutoff(float cutoff)
        {
            mData.alphaCutoff = cutoff;
            return *this;
        }

        /**
         * @brief Dissolve the base of a cut-out with dithering, for grass
         * that meets the ground. `height` is the fraction of the atlas tile
         * that fades (0 turns it off), `rows` the tile rows of the atlas and
         * `baseAtTop` is for meshes whose base is at the higher `v`.
         */
        MaterialBuilder& SetBottomFade(float height, std::uint32_t rows = 1,
                                       bool baseAtTop = false)
        {
            const float clamped = std::clamp(height, 0.0f, 0.999f);
            const float packed =
                clamped > 0.0f
                    ? static_cast<float>(std::max(rows, 1u)) + clamped
                    : 0.0f;
            mData.bottomFade = baseAtTop ? -packed : packed;
            return *this;
        }

        MaterialBuilder& SetAlphaMode(AlphaMode mode)
        {
            mData.alphaMode = mode;
            return *this;
        }

        MaterialBuilder& SetClearcoat(float weight)
        {
            mData.clearcoat = weight;
            return *this;
        }

        MaterialBuilder& SetClearcoatRoughness(float roughness)
        {
            mData.clearcoatRoughness = roughness;
            return *this;
        }

        /// Above zero enables OIT and screen-space refraction.
        MaterialBuilder& SetTransmission(float transmission)
        {
            mData.transmission = transmission;
            return *this;
        }

        /// Thickness of the volume behind the surface, in mesh units (the
        /// instance scale applies). 0, the default, is a thin wall: light
        /// crosses it without being displaced.
        MaterialBuilder& SetThickness(float thickness)
        {
            mData.thickness = thickness;
            return *this;
        }

        /// White light turns into `color` after `distance` metres inside the
        /// volume (Beer-Lambert). A distance of 0, the default, multiplies the
        /// transmitted light by `color` whatever the path.
        MaterialBuilder& SetAttenuation(const Vec3& color, float distance)
        {
            mData.attenuationColor    = color;
            mData.attenuationDistance = distance;
            return *this;
        }

        /// Strength of the dielectric reflection (OpenPBR specular_weight,
        /// glTF specularFactor). Metals ignore it.
        MaterialBuilder& SetSpecularWeight(float weight)
        {
            mData.specularWeight = weight;
            return *this;
        }

        /**
         * @brief Sets every parameter from an OpenPBR surface.
         *
         * Alpha mode becomes Blend when the surface transmits or is not fully
         * opaque, else Opaque. Textures, flags and technique are kept.
         */
        MaterialBuilder& SetOpenPbr(const OpenPbrSurface& surface);

        /// Index of refraction: the dielectric reflectance, and the bending of
        /// light through a volume.
        MaterialBuilder& SetIor(float ior)
        {
            mData.ior = ior;
            return *this;
        }
        /// @}

        /// @name Flags and technique
        /// @{
        /// Replaces the whole MaterialFlags set (PackedMR, Unlit,
        /// DoubleSided, ReceiveShadow).
        MaterialBuilder& SetFlags(MaterialFlags flags)
        {
            mData.flags = flags;
            return *this;
        }

        /// Opaque G-buffer technique (see MaterialTechniqueRegistry; 0 is
        /// the stock PBR path).
        MaterialBuilder& SetTechniqueId(std::uint32_t techniqueId)
        {
            mData.techniqueId = techniqueId;
            return *this;
        }
        /// @}

        /**
         * @brief Sets one of the values read by custom techniques.
         *
         * The stock PBR path ignores them. An index at or above
         * kMaterialCustomParams is ignored.
         */
        MaterialBuilder& SetCustomParam(std::uint32_t index, const Vec4& value)
        {
            if (index < kMaterialCustomParams)
                mData.custom[index] = value;
            return *this;
        }

        /**
         * @brief Sets a diagnostic name shown in log output.
         *
         * Applied by Build() and Apply(). An empty name leaves the material's
         * name unchanged on Apply() and unnamed on Build().
         * @param name Name for the material
         * @return Reference to this for chaining
         */
        MaterialBuilder& SetDebugName(std::string_view name)
        {
            mDebugName = std::string(name);
            return *this;
        }

        /**
         * @brief Creates a new material from the current fields.
         * @return Handle of the new material
         */
        [[nodiscard]] MaterialHandle Build();

        /**
         * @brief Writes the current fields to the material given to Edit().
         * @return false when the builder has no target or the material is
         *         stale; nothing is written in that case
         */
        bool Apply();

      private:
        friend class MaterialPool;

        /// Material fields. The pool stores and reads these.
        struct Data
        {
            std::optional<TextureHandle> albedo;
            std::optional<TextureHandle> normal;
            std::optional<TextureHandle> roughness;
            std::optional<TextureHandle> emissive;
            std::optional<TextureHandle> metalness;
            std::optional<TextureHandle> occlusion;
            std::optional<TextureHandle> transmissionMap;

            Vec4  albedoFactor { 1.f, 1.f, 1.f, 1.f };
            float roughnessFactor = 1.f;
            /// Unset: 1 with a metalness (or packed) map, else 0.
            std::optional<float> metalnessFactor;
            /// Unset: white with an emissive map, else black.
            std::optional<Vec3> emissiveFactor;
            float               aoFactor           = 1.f;
            float               alphaCutoff        = 0.f;
            float               bottomFade         = 0.f; ///< Packed, optics.w
            AlphaMode           alphaMode          = AlphaMode::Opaque;
            float               clearcoat          = 0.f;
            float               clearcoatRoughness = 0.03f;
            float               transmission       = 0.f;
            float               ior                = 1.5f;
            float               specularWeight     = 1.f;
            float               thickness          = 0.f;
            Vec3                attenuationColor { 1.f, 1.f, 1.f };
            float               attenuationDistance = 0.f;
            MaterialFlags       flags       = MaterialFlags::ReceiveShadow;
            std::uint32_t       techniqueId = 0;

            std::array<Vec4, kMaterialCustomParams> custom {};
        };

        skr::Arc<MaterialPool> mPool; ///< Pool that receives the material
        Data                   mData {};
        std::string            mDebugName;
        std::optional<MaterialHandle> mTarget; ///< Set by Edit()
    };

} // namespace FREYA_NAMESPACE
