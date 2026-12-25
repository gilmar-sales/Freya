#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/Vertex.hpp"
#include "Freya/Config.hpp"
#include "Freya/Math/Math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// Material layers a terrain can blend.
    constexpr std::uint32_t kTerrainMaxLayers = 8;

    /// Largest number of height samples per side.
    constexpr std::uint32_t kTerrainMaxResolution = 2049;

    /// Levels of detail built for one terrain chunk.
    constexpr std::uint32_t kTerrainChunkLods = 4;

    /**
     * @brief Size and sampling of a terrain.
     *
     * The terrain is centred on its local origin: X spans
     * [-width / 2, width / 2] and Z spans [-depth / 2, depth / 2].
     */
    struct TerrainDesc
    {
        std::uint32_t resolution = 257; ///< Height samples per side
        std::uint32_t chunkSize  = 64;  ///< Quads per chunk side
        float         width      = 256.0f;
        float         depth      = 256.0f;
        float         minHeight  = -64.0f;
        float         maxHeight  = 192.0f;

        bool operator==(const TerrainDesc&) const = default;
    };

    /// Inclusive rectangle of samples. Default constructed, it is empty.
    struct TerrainRect
    {
        std::uint32_t x0 = 1;
        std::uint32_t z0 = 1;
        std::uint32_t x1 = 0;
        std::uint32_t z1 = 0;

        [[nodiscard]] bool Empty() const { return x1 < x0 || z1 < z0; }

        FRA_API void Add(std::uint32_t x, std::uint32_t z);
        FRA_API void Add(const TerrainRect& other);
    };

    /// Shape of the brush edge, from the hardness radius to the rim.
    enum class TerrainFalloff : std::uint8_t
    {
        Smooth,
        Linear,
        Sphere,
        Tip,
    };

    /// Circular brush in terrain local XZ metres.
    struct TerrainBrush
    {
        Vec2           center {};
        float          radius   = 8.0f;
        float          hardness = 0.0f; ///< 0..1, full strength inside
        TerrainFalloff falloff  = TerrainFalloff::Smooth;

        /// Weight 0..1 at @p distance from the centre.
        [[nodiscard]] FRA_API float Weight(float distance) const;
    };

    /// Fractal noise parameters, shared by the noise brush and Generate.
    struct TerrainNoise
    {
        std::uint32_t seed       = 1;
        float         frequency  = 0.01f; ///< Cycles per metre
        std::uint32_t octaves    = 5;
        float         lacunarity = 2.0f;
        float         gain       = 0.5f;
        float         warp       = 0.0f; ///< Domain warp distance in metres
        bool          ridged     = false;
    };

    /// Whole terrain generation.
    struct TerrainGenerator
    {
        TerrainNoise noise {};
        float        baseHeight = 0.0f;
        float        amplitude  = 32.0f;
        float        island     = 0.0f; ///< 0..1, lowers the borders
        float        terrace    = 0.0f; ///< Step height; 0 is off
    };

    /// Droplet based hydraulic erosion.
    struct TerrainErosion
    {
        std::uint32_t seed        = 1;
        std::uint32_t droplets    = 2000;
        std::uint32_t lifetime    = 32;
        float         inertia     = 0.05f;
        float         capacity    = 4.0f;
        float         deposition  = 0.3f;
        float         erosion     = 0.3f;
        float         evaporation = 0.01f;
        float         gravity     = 4.0f;
    };

    /// Automatic painting of one layer by height and slope.
    struct TerrainPaintRule
    {
        std::uint32_t layer     = 0;
        float         minHeight = -1.0e9f;
        float         maxHeight = 1.0e9f;
        float         minSlope  = 0.0f;  ///< Degrees
        float         maxSlope  = 90.0f; ///< Degrees
        float         blend     = 4.0f;  ///< Soft edge, metres and degrees
    };

    using TerrainWeights = std::array<std::uint8_t, kTerrainMaxLayers>;

    /// Copy of a rectangle of terrain, used for undo.
    struct TerrainPatch
    {
        TerrainRect                 rect {};
        std::vector<float>          heights;
        std::vector<TerrainWeights> weights;
        std::vector<std::uint8_t>   holes;

        [[nodiscard]] std::size_t Bytes() const
        {
            return heights.size() * sizeof(float) +
                   weights.size() * sizeof(TerrainWeights) + holes.size();
        }
    };

    /// Render geometry of one chunk, in terrain local space.
    struct TerrainMesh
    {
        std::vector<Vertex> vertices;
        /// LOD0 first. Holes are degenerate triangles, so the sizes depend
        /// only on the chunk size.
        std::vector<std::vector<std::uint32_t>> lods;
    };

    /**
     * @brief CPU heightfield with material weights and holes.
     *
     * It does not use the GPU: it may be edited, generated and serialised on
     * any thread (one writer at a time). Every operation returns the samples
     * it changed. Chunk revisions let renderers, physics and navigation find
     * what to rebuild.
     */
    class FRA_API TerrainData
    {
      public:
        /// @throws std::invalid_argument when @p desc is not valid.
        explicit TerrainData(const TerrainDesc& desc          = {},
                             float              initialHeight = 0.0f);

        [[nodiscard]] static bool IsValid(const TerrainDesc& desc);

        [[nodiscard]] const TerrainDesc& Desc() const { return mDesc; }

        /// Distance between samples in X and Z.
        [[nodiscard]] Vec2 Spacing() const;

        [[nodiscard]] std::uint32_t ChunksPerSide() const
        {
            return (mDesc.resolution - 1) / mDesc.chunkSize;
        }

        /// Local XZ of a sample.
        [[nodiscard]] Vec2 SamplePosition(std::uint32_t x,
                                          std::uint32_t z) const;

        /// @name Samples
        /// @{
        [[nodiscard]] float Height(std::uint32_t x, std::uint32_t z) const;
        void SetHeight(std::uint32_t x, std::uint32_t z, float height);

        [[nodiscard]] TerrainWeights Weights(std::uint32_t x,
                                             std::uint32_t z) const;
        void SetWeights(std::uint32_t x, std::uint32_t z,
                        const TerrainWeights& weights);

        /// Holes are per cell: cell (x, z) has samples x..x+1, z..z+1.
        [[nodiscard]] bool CellHole(std::uint32_t x, std::uint32_t z) const;
        void SetCellHole(std::uint32_t x, std::uint32_t z, bool hole);

        [[nodiscard]] std::span<const float> Heights() const
        {
            return mHeights;
        }

        [[nodiscard]] std::span<const TerrainWeights> AllWeights() const
        {
            return mWeights;
        }
        /// @}

        /// @name Queries in local XZ. Positions outside are clamped.
        /// @{
        /// Height of the rendered triangles (LOD0) at @p position.
        [[nodiscard]] float SampleHeight(Vec2 position) const;
        [[nodiscard]] Vec3  SampleNormal(Vec2 position) const;
        [[nodiscard]] float SlopeDegrees(Vec2 position) const;
        [[nodiscard]] bool  IsHole(Vec2 position) const;
        [[nodiscard]] bool  Contains(Vec2 position) const;

        /// Distance along a local space ray to the surface, skipping holes.
        [[nodiscard]] std::optional<float> Raycast(const Ray& ray) const;
        /// @}

        /// @name Sculpting
        /// @{
        /// Adds @p metres at the centre; negative lowers.
        TerrainRect Raise(const TerrainBrush& brush, float metres);
        /// Blends towards the neighbourhood average. @p amount is 0..1.
        TerrainRect Smooth(const TerrainBrush& brush, float amount);
        /// Blends towards @p height. @p amount is 0..1.
        TerrainRect Flatten(const TerrainBrush& brush, float height,
                            float amount);
        TerrainRect Noise(const TerrainBrush& brush, const TerrainNoise& noise,
                          float metres);
        TerrainRect Terrace(const TerrainBrush& brush, float step,
                            float amount);
        /// Adds a grey image (0..1, row major) over the brush square,
        /// rotated by @p radians.
        TerrainRect Stamp(const TerrainBrush&    brush,
                          std::span<const float> image,
                          std::uint32_t imageWidth, std::uint32_t imageHeight,
                          float metres, float radians = 0.0f);
        /// Straight slope from (from.x, from.z) to (to.x, to.z), with the
        /// heights from.y and to.y.
        TerrainRect Ramp(const Vec3& from, const Vec3& to, float halfWidth,
                         float hardness);
        /// Material sliding down slopes steeper than @p talusDegrees.
        TerrainRect ThermalErosion(const TerrainBrush& brush,
                                   float               talusDegrees,
                                   std::uint32_t       iterations);
        TerrainRect HydraulicErosion(const TerrainBrush&   brush,
                                     const TerrainErosion& erosion);
        TerrainRect Generate(const TerrainGenerator& generator);
        /// @}

        /// @name Painting and holes
        /// @{
        /// Moves weight towards @p layer. @p amount is 0..1.
        TerrainRect Paint(const TerrainBrush& brush, std::uint32_t layer,
                          float amount);
        /// Replaces the weights of the whole terrain; later rules win.
        TerrainRect AutoPaint(std::span<const TerrainPaintRule> rules);
        TerrainRect SetHoles(const TerrainBrush& brush, bool hole);
        /// @}

        /// @name Undo and whole terrain operations
        /// @{
        [[nodiscard]] TerrainPatch Capture(const TerrainRect& rect) const;
        TerrainRect                Apply(const TerrainPatch& patch);

        /// The same landscape with another size or sampling.
        [[nodiscard]] TerrainData Resample(const TerrainDesc& desc) const;

        /// Little endian 16-bit heights of any square resolution, mapped to
        /// [minHeight, maxHeight] and resampled. False on a bad size.
        bool ImportRaw16(std::span<const std::byte> bytes);
        [[nodiscard]] std::vector<std::byte> ExportRaw16() const;

        /// Compact binary form. Heights are quantised to 16 bits over
        /// [minHeight, maxHeight].
        [[nodiscard]] std::vector<std::byte>            Serialize() const;
        [[nodiscard]] static std::optional<TerrainData> Deserialize(
            std::span<const std::byte> bytes);
        /// @}

        /// @name Change tracking
        /// Revisions are unique across instances: equal revisions mean equal
        /// content, so a copy restored by undo is detected.
        /// @{
        /// Of heights and holes of a chunk.
        [[nodiscard]] std::uint64_t GeometryRevision(std::uint32_t cx,
                                                     std::uint32_t cz) const;
        [[nodiscard]] std::uint64_t WeightRevision(std::uint32_t cx,
                                                   std::uint32_t cz) const;
        /// Changes with every edit.
        [[nodiscard]] std::uint64_t Revision() const { return mRevision; }
        /// @}

        /// Geometry of chunk (cx, cz) with skirts and LODs. texCoord holds
        /// sample coordinates.
        [[nodiscard]] TerrainMesh BuildChunkMesh(std::uint32_t cx,
                                                 std::uint32_t cz) const;

      private:
        [[nodiscard]] std::size_t index(std::uint32_t x, std::uint32_t z) const
        {
            return static_cast<std::size_t>(z) * mDesc.resolution + x;
        }

        [[nodiscard]] TerrainRect brushRect(const Vec2& lo,
                                            const Vec2& hi) const;
        [[nodiscard]] float       clampHeight(float height) const;
        void                      touchGeometry(const TerrainRect& rect);
        void                      touchWeights(const TerrainRect& rect);
        void touch(std::vector<std::uint64_t>& revisions,
                   const TerrainRect& rect, std::uint32_t halo);

        TerrainDesc                 mDesc;
        std::vector<float>          mHeights;
        std::vector<TerrainWeights> mWeights;
        std::vector<std::uint8_t>   mHoles;
        std::vector<std::uint64_t>  mGeometryRevisions;
        std::vector<std::uint64_t>  mWeightRevisions;
        std::uint64_t               mRevision = 0;
    };

} // namespace FREYA_NAMESPACE
