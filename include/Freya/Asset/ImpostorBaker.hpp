#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/Impostor.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief One mesh of the object being baked.
     */
    struct ImpostorBakePart
    {
        MeshHandle     mesh {};
        MaterialHandle material {};
        /// Placement inside the object (identity for static model imports).
        Mat4 transform { 1.0f };
    };

    struct ImpostorBakeOptions
    {
        ImpostorMode mode = ImpostorMode::Hemisphere;
        /// Frames per atlas side, 2 to 32.
        std::uint32_t gridSize = 8;
        /// Texels per frame side: a power of two from 8 to 1024.
        std::uint32_t frameSize = 64;
        /// Samples per texel side, 1 to 4, resolved into the coverage alpha.
        std::uint32_t supersample = 4;
        /// Also return the texels of every mip level (tools and tests).
        bool keepPixels = false;
    };

    /**
     * @brief CPU copy of a baked atlas: mip levels of RGBA8 texels, rows
     * top to bottom.
     */
    struct ImpostorPixels
    {
        std::vector<std::vector<std::uint8_t>> albedo;
        std::vector<std::vector<std::uint8_t>> normalDepth;
        std::vector<std::vector<std::uint8_t>> material;
    };

    struct ImpostorBakeResult
    {
        ImpostorAtlas  atlas;
        ImpostorPixels pixels; ///< Empty unless keepPixels was set
    };

    /**
     * @brief Renders octahedral impostor atlases from meshes.
     *
     * Every frame is an orthographic view of LOD0 with the material inputs
     * only: no lighting, shadows or post-processing, so the impostor can be
     * lit at run time. Blend materials are skipped, mask materials are alpha
     * tested, emissive is not captured and skinned meshes are baked in their
     * bind pose.
     *
     * Bake submits to the graphics queue and waits: call it while loading,
     * on the thread that owns the GPU. Requires a live window.
     */
    class FRA_API ImpostorBaker
    {
      public:
        /// @param serviceProvider A window's services, normally
        /// GetMainServiceProvider(); the root provider cannot resolve the
        /// per-window services the bake needs.
        explicit ImpostorBaker(
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /**
         * @return nullopt, with a logged reason, when the options or handles
         * are invalid, the atlas exceeds the device limits or the texture
         * pool is full.
         */
        [[nodiscard]] std::optional<ImpostorBakeResult> Bake(
            std::span<const ImpostorBakePart> parts,
            const ImpostorBakeOptions&        options = {});

      private:
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };

} // namespace FREYA_NAMESPACE
