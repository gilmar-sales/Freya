#include "Freya/Terrain/Terrain.hpp"

#include "Freya/Asset/MaterialBuilder.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Core/Vulkan/Device.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <map>

namespace FREYA_NAMESPACE
{
    namespace
    {
        // Must match Shaders/Material/terrain.frag (std430).
        struct LayerGpu
        {
            std::array<std::uint32_t, 4> textures {}; // albedo, normal, orm, 3D
            Vec4                         tintTile {};
            Vec4                         surface {}; // rough, metal, nrm, blend
        };

        struct TerrainGpu
        {
            std::array<std::uint32_t, 4> info {};   // res, layers, first sample
            Vec4                         cursor {}; // x, z, radius, hard
            Vec4                         cursorColor {}; // rgb, visible
            Vec4                         appearance {};  // tiling, macro
            std::array<LayerGpu, kTerrainMaxLayers> layers {};
        };

        static_assert(sizeof(TerrainGpu) * kMaxTerrains == kTerrainHeaderBytes,
                      "TerrainGpu must match GLSL");
        static_assert(sizeof(TerrainWeights) == 8);

        /// Weight samples that fit: one 2049 and one 1025 terrain.
        constexpr std::uint32_t kWeightCapacity = 2049u * 2049u + 1025u * 1025u;

        struct Chunk
        {
            MeshHandle    mesh {};
            std::uint64_t geometry = 0;
            std::uint64_t weights  = 0;
        };
    } // namespace

    struct TerrainPool::State
    {
        skr::Arc<Device>                      device;
        skr::Arc<MeshPool>                    meshes;
        skr::Arc<MaterialPool>                materials;
        skr::Arc<TexturePool>                 textures;
        skr::Arc<MaterialDescriptorResources> descriptors;

        skr::Arc<Buffer>               buffer;
        std::array<bool, kMaxTerrains> used {};
        // Free weight ranges: first sample -> count.
        std::map<std::uint32_t, std::uint32_t> free;
        // The MeshPool never returns geometry, so chunk meshes are reused.
        std::map<std::uint32_t, std::vector<MeshHandle>> spare; // by chunk size

        void Allocate()
        {
            if (buffer)
                return;
            const std::vector<std::byte> zero(kTerrainHeaderBytes);
            auto                         created =
                BufferBuilder(device)
                    .SetUsage(BufferUsage::Storage)
                    .SetSize(
                        kTerrainHeaderBytes +
                        std::size_t(kWeightCapacity) * sizeof(TerrainWeights))
                    .Build();
            created->Copy(zero.data(), zero.size(), 0);
            device->WaitIdle();
            descriptors->SetTerrainBuffer(created);
            buffer = created;
            free.emplace(0u, kWeightCapacity);
        }

        std::optional<std::uint32_t> Take(const std::uint32_t count)
        {
            for (auto it = free.begin(); it != free.end(); ++it)
            {
                if (it->second < count)
                    continue;
                const auto first = it->first;
                const auto left  = it->second - count;
                free.erase(it);
                if (left > 0)
                    free.emplace(first + count, left);
                return first;
            }
            return std::nullopt;
        }

        void Give(std::uint32_t first, std::uint32_t count)
        {
            auto next = free.lower_bound(first);
            if (next != free.end() && first + count == next->first)
            {
                count += next->second;
                next = free.erase(next);
            }
            if (next != free.begin())
            {
                const auto prev = std::prev(next);
                if (prev->first + prev->second == first)
                {
                    prev->second += count;
                    return;
                }
            }
            free.emplace(first, count);
        }
    };

    struct Terrain::Impl
    {
        skr::Arc<TerrainPool::State> state;
        std::uint32_t                slot = 0;
        MaterialHandle               material {};
        TerrainGpu                   gpu {};
        TerrainDesc                  desc {};
        std::vector<Chunk>           chunks;
        std::uint32_t                firstSample = 0;
        std::uint32_t                samples     = 0;
        std::uint64_t                revision    = 0;
        std::size_t                  pending     = 0;

        void Publish()
        {
            state->device->Write(*state->buffer, &gpu, sizeof(TerrainGpu),
                                 slot * sizeof(TerrainGpu));
        }

        void Release()
        {
            auto& spare = state->spare[desc.chunkSize];
            for (const auto& chunk : chunks)
                if (chunk.mesh.IsValid())
                    spare.push_back(chunk.mesh);
            chunks.clear();
            if (samples > 0)
                state->Give(firstSample, samples);
            samples  = 0;
            revision = 0;
            pending  = 0;
        }

        bool Reshape(const TerrainData& data)
        {
            Release();
            desc             = data.Desc();
            const auto count = desc.resolution * desc.resolution;
            const auto first = state->Take(count);
            if (!first)
                return false;
            firstSample = *first;
            samples     = count;
            chunks.resize(
                std::size_t(data.ChunksPerSide()) * data.ChunksPerSide());
            gpu.info[0] = desc.resolution;
            gpu.info[2] = firstSample;
            Publish();
            return true;
        }

        bool SyncMesh(const TerrainData& data, const std::uint32_t x,
                      const std::uint32_t z, Chunk& chunk)
        {
            const auto mesh = data.BuildChunkMesh(x, z);
            if (!chunk.mesh.IsValid())
            {
                auto& spare = state->spare[desc.chunkSize];
                if (spare.empty())
                {
                    chunk.mesh = state->meshes->CreateMesh(
                        mesh.vertices, std::span(mesh.lods));
                    return chunk.mesh.IsValid();
                }
                chunk.mesh = spare.back();
                spare.pop_back();
            }
            return state->meshes->UpdateMesh(
                chunk.mesh, mesh.vertices, std::span(mesh.lods));
        }

        void SyncWeights(const TerrainData& data, const std::uint32_t cx,
                         const std::uint32_t cz)
        {
            const auto weights = data.AllWeights();
            const auto row     = std::size_t(desc.chunkSize) + 1;
            for (std::uint32_t j = 0; j <= desc.chunkSize; ++j)
            {
                const auto at =
                    std::size_t(cz * desc.chunkSize + j) * desc.resolution +
                    cx * desc.chunkSize;
                state->device->Write(
                    *state->buffer, weights.data() + at,
                    row * sizeof(TerrainWeights),
                    kTerrainHeaderBytes +
                        (firstSample + at) * sizeof(TerrainWeights));
            }
        }
    };

    Terrain::Terrain(std::unique_ptr<Impl> impl) : mImpl(std::move(impl))
    {
    }

    Terrain::~Terrain()
    {
        mImpl->Release();
        mImpl->state->materials->Destroy(mImpl->material);
        mImpl->state->used[mImpl->slot] = false;
    }

    bool Terrain::Sync(const TerrainData& data)
    {
        return Sync(data, std::numeric_limits<std::size_t>::max());
    }

    std::size_t Terrain::PendingChunks() const
    {
        return mImpl->pending;
    }

    bool Terrain::Sync(const TerrainData& data, std::size_t maxChunks)
    {
        auto& i = *mImpl;
        if (data.Desc() != i.desc || i.chunks.empty())
        {
            if (!i.Reshape(data))
                return false;
        }
        else if (data.Revision() == i.revision && i.pending == 0)
            return true;
        i.pending = 0;

        const auto side = data.ChunksPerSide();
        for (std::uint32_t z = 0; z < side; ++z)
            for (std::uint32_t x = 0; x < side; ++x)
            {
                auto&      chunk    = i.chunks[std::size_t(z) * side + x];
                const auto geometry = data.GeometryRevision(x, z);
                if (chunk.geometry != geometry)
                {
                    if (maxChunks == 0)
                    {
                        ++i.pending;
                        continue;
                    }
                    --maxChunks;
                    if (!i.SyncMesh(data, x, z, chunk))
                        return false;
                    chunk.geometry = geometry;
                }
                const auto weights = data.WeightRevision(x, z);
                if (chunk.weights != weights)
                {
                    i.SyncWeights(data, x, z);
                    chunk.weights = weights;
                }
            }
        // An unfinished terrain keeps the old revision, so the next call goes
        // on.
        if (i.pending == 0)
            i.revision = data.Revision();
        return true;
    }

    void Terrain::SetLayers(const std::span<const TerrainLayer> layers)
    {
        auto&      i = *mImpl;
        const auto count =
            std::min<std::size_t>(layers.size(), kTerrainMaxLayers);
        const auto index = [](const std::optional<TextureHandle>& texture) {
            return texture ? TexturePool::BindlessIndex(*texture)
                           : kBindlessWhiteTexture;
        };
        i.gpu.info[1] = static_cast<std::uint32_t>(count);
        for (std::size_t l = 0; l < count; ++l)
        {
            const auto& layer = layers[l];
            auto&       out   = i.gpu.layers[l];
            const auto  format =
                layer.albedo ? i.state->textures->GetFormat(*layer.albedo)
                             : std::nullopt;
            const std::uint32_t options = (layer.triplanar ? 1u : 0u) |
                                          (format && IsSrgb(*format) ? 2u : 0u);
            out.textures = { index(layer.albedo), index(layer.normal),
                             index(layer.orm), options };
            out.tintTile = Vec4(layer.tint, std::max(layer.tileSize, 0.01f));
            out.surface  = Vec4(layer.roughness, layer.metalness,
                                layer.normalStrength, layer.heightBlend);
        }
        i.Publish();
    }

    void Terrain::SetAppearance(const TerrainAppearance& appearance)
    {
        mImpl->gpu.appearance =
            Vec4(appearance.antiTiling, appearance.macroVariation, 0.0f, 0.0f);
        mImpl->Publish();
    }

    void Terrain::SetCursor(const TerrainCursor& cursor)
    {
        mImpl->gpu.cursor = Vec4(
            cursor.center.x, cursor.center.z, cursor.radius, cursor.hardness);
        mImpl->gpu.cursorColor =
            Vec4(cursor.color, cursor.visible ? 1.0f : 0.0f);
        mImpl->Publish();
    }

    void Terrain::Append(std::vector<SceneInstanceUpload>& out,
                         const SceneTransform&             transform,
                         const std::uint32_t               entityId,
                         const bool                        castShadows) const
    {
        for (const auto& chunk : mImpl->chunks)
        {
            if (!chunk.mesh.IsValid())
                continue;
            out.push_back(SceneInstanceUpload {
                .transform   = transform,
                .mesh        = chunk.mesh,
                .material    = mImpl->material,
                .entityId    = entityId,
                .techniqueId = kTerrainTechnique,
                .flags       = castShadows ? SceneInstanceFlags::CastShadows
                                           : SceneInstanceFlags::None,
            });
        }
    }

    std::size_t Terrain::ChunkCount() const
    {
        return mImpl->chunks.size();
    }

    TerrainPool::TerrainPool(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mState(skr::MakeArc<State>())
    {
        mState->device    = serviceProvider->GetService<Device>();
        mState->meshes    = serviceProvider->GetService<MeshPool>();
        mState->materials = serviceProvider->GetService<MaterialPool>();
        mState->textures  = serviceProvider->GetService<TexturePool>();
        mState->descriptors =
            serviceProvider->GetService<MaterialDescriptorResources>();
    }

    TerrainPool::~TerrainPool() = default;

    std::unique_ptr<Terrain> TerrainPool::Create()
    {
        const auto free =
            std::find(mState->used.begin(), mState->used.end(), false);
        if (free == mState->used.end())
            return nullptr;
        mState->Allocate();

        auto impl   = std::make_unique<Terrain::Impl>();
        impl->state = mState;
        impl->slot  = static_cast<std::uint32_t>(free - mState->used.begin());
        // The shader reads the slot from the roughness factor.
        impl->material =
            MaterialBuilder(mState->materials)
                .SetRoughnessFactor(static_cast<float>(impl->slot))
                .SetTechniqueId(kTerrainTechnique)
                .SetDebugName("Terrain")
                .Build();
        *free = true;

        auto terrain = std::make_unique<Terrain>(std::move(impl));
        terrain->SetLayers({});
        terrain->SetAppearance({});
        terrain->SetCursor({});
        return terrain;
    }

} // namespace FREYA_NAMESPACE
