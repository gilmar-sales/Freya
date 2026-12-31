#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Config.hpp"
#include "Freya/Math/Math.hpp"
#include "Freya/Scene/AssetHandle.hpp"
#include "Freya/Terrain/TerrainData.hpp"

#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief One paintable surface of a terrain.
     *
     * Textures tile in world XZ. A missing albedo shows the tint alone.
     */
    struct TerrainLayer
    {
        std::optional<TextureHandle> albedo; ///< sRGB colour
        std::optional<TextureHandle> normal; ///< Tangent space
        std::optional<TextureHandle> orm;    ///< R AO, G roughness, B metal
        Vec3                         tint { 1.0f, 1.0f, 1.0f }; ///< Linear
        float                        tileSize = 4.0f; ///< Metres per repetition
        float                        roughness      = 0.9f;
        float                        metalness      = 0.0f;
        float                        normalStrength = 1.0f;
        /// 0 blends layers linearly; 1 lets the bright parts of the albedo
        /// stick out at the transition.
        float heightBlend = 0.5f;
        /// Project from three sides, so cliffs do not stretch.
        bool triplanar = false;
    };

    /// Brush outline drawn on the terrain surface.
    struct TerrainCursor
    {
        bool  visible = false;
        Vec3  center {}; ///< World space
        float radius   = 1.0f;
        float hardness = 0.0f;
        Vec3  color { 0.25f, 0.65f, 1.0f };
    };

    /// Look of the whole terrain.
    struct TerrainAppearance
    {
        float antiTiling     = 0.5f;  ///< 0..1, hides texture repetition
        float macroVariation = 0.15f; ///< 0..1, large scale brightness noise
    };

    /**
     * @brief GPU side of one TerrainData: chunk meshes, material and weights.
     *
     * Chunks are ordinary meshes of the MeshPool, so they are frustum and
     * occlusion culled, pick a LOD, cast shadows and can be picked like any
     * other instance. All methods run on the render thread. Create it with
     * TerrainPool and destroy it before the device.
     */
    class FRA_API Terrain
    {
      public:
        struct Impl;
        explicit Terrain(std::unique_ptr<Impl> impl);
        ~Terrain();

        Terrain(const Terrain&)            = delete;
        Terrain& operator=(const Terrain&) = delete;

        /// Uploads what changed since the last call. Cheap when nothing did.
        /// @return false when the terrain could not be stored.
        bool Sync(const TerrainData& data);

        /// Like Sync, but stores the meshes of at most @p maxChunks chunks, so
        /// a large terrain can be built over several frames. Call it until
        /// PendingChunks() is 0; chunks not stored yet are not appended.
        bool Sync(const TerrainData& data, std::size_t maxChunks);

        /// Chunks the last Sync left for a later call.
        [[nodiscard]] std::size_t PendingChunks() const;

        /// Up to kTerrainMaxLayers; the textures must stay alive.
        void SetLayers(std::span<const TerrainLayer> layers);
        void SetAppearance(const TerrainAppearance& appearance);
        void SetCursor(const TerrainCursor& cursor);

        /**
         * @brief Append one instance per chunk, for
         * Renderer::UploadSceneInstances.
         */
        void Append(std::vector<SceneInstanceUpload>& out,
                    const SceneTransform& transform, std::uint32_t entityId,
                    bool castShadows = true) const;

        [[nodiscard]] std::size_t ChunkCount() const;

      private:
        std::unique_ptr<Impl> mImpl;
    };

    /// Device wide owner of terrain GPU storage. Resolve it from the DI
    /// container, like MeshPool.
    class FRA_API TerrainPool
    {
      public:
        struct State;

        TerrainPool(const skr::Arc<skr::ServiceProvider>& serviceProvider);
        ~TerrainPool();

        /// nullptr when kMaxTerrains terrains are alive.
        [[nodiscard]] std::unique_ptr<Terrain> Create();

      private:
        skr::Arc<State> mState;
    };

} // namespace FREYA_NAMESPACE
