#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/LodPartMatch.hpp"

#include "Freya/Asset/AssimpImport.hpp"
#include "Freya/Asset/SkinnedModelImportImpl.hpp"

#include "Freya/Asset/FoliageAnalysis.hpp"
#include "Freya/Asset/MaterialBuilder.hpp"
#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/MeshLod.hpp"
#include "Freya/Asset/MeshPoolGpu.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/CommandPoolBuilder.hpp"
#include "Freya/Containers/SlotMap.hpp"
#include "Freya/Containers/SlotRecycleQueue.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Internal/DeviceEpoch.hpp"

#ifndef NDEBUG
    #undef __OPTIMIZE__
#endif
#ifndef NDEBUG
    #define __OPTIMIZE__ 1
#endif

#include <assimp/GltfMaterial.h>
#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Freya/Internal/TangentSigns.hpp"
#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    constexpr auto MegaBytes           = 1024 * 1024;
    constexpr auto MinVertexBufferSize = 4 * MegaBytes;
    constexpr auto MinIndexBufferSize  = 4 * MegaBytes;
    /// Meshes of one model share transfer submits of about this size, so a
    /// large model neither submits per mesh nor needs one huge staging buffer.
    constexpr std::uint64_t MeshBatchSize = 16 * MegaBytes;

    struct PreparedSubmesh
    {
        std::vector<Vertex>                     vertices;
        std::vector<std::uint32_t>              indices; ///< LOD0, until built
        std::vector<std::vector<std::uint32_t>> lods;
        std::vector<float> screenSizes; ///< per LOD; empty = all default
        unsigned           materialIndex = 0;
    };

    struct PreparedModel::Impl
    {
        Assimp::Importer             importer; // owns `scene`
        const aiScene*               scene = nullptr;
        std::string                  directory; // empty for memory imports
        std::vector<PreparedSubmesh> submeshes;
        std::optional<MeshLod>       impostor; ///< applied on commit
    };

    struct MeshPool::Impl
    {
        struct ImpostorGroup
        {
            std::vector<MeshHandle> meshes; ///< empty = free slot
            /// Atlas maps baked for a MeshLod::Impostor level.
            std::vector<TextureHandle> ownedTextures;
            ImpostorInfo               info {};
        };

        /// Index is Mesh::impostor - 1. Guarded by `lock`.
        std::vector<ImpostorGroup> impostors;

        /// Caller holds `lock`.
        void releaseImpostor(const std::uint32_t impostor)
        {
            if (impostor == 0 || impostor > impostors.size())
                return;
            for (const auto handle : impostors[impostor - 1].meshes)
            {
                if (auto* mesh = meshes.Find(handle))
                {
                    mesh->impostor      = 0;
                    mesh->impostorOwner = false;
                }
            }
            auto& owned = impostors[impostor - 1].ownedTextures;
            releasedTextures.insert(
                releasedTextures.end(), owned.begin(), owned.end());
            impostors[impostor - 1] = {};
            ++revision;
        }

        /// Owned atlas maps of released impostors. Guarded by `lock`.
        std::vector<TextureHandle> releasedTextures;

        /// Call without `lock`.
        void destroyReleasedTextures()
        {
            std::vector<TextureHandle> textures;
            {
                SpinLockGuard guard(lock);
                textures.swap(releasedTextures);
            }
            for (const auto texture : textures)
                texturePool->Destroy(texture);
        }

        skr::Arc<Device>         device;
        skr::Arc<PhysicalDevice> physicalDevice;
        // Private to this pool and guarded by `uploadMutex`: Vulkan command
        // pools may not be used by two threads at once.
        skr::Arc<CommandPool>           commandPool;
        skr::Arc<skr::Logger<MeshPool>> logger;
        skr::Arc<MaterialPool>          materialPool;
        skr::Arc<TexturePool>           texturePool;

        std::vector<skr::Arc<Buffer>> stagingBuffers;

        // Serializes uploads and guards the staging buffers, the command pool
        // and the used ranges below. Held across GPU waits, so it is a mutex,
        // and always taken before `lock`. The renderer never takes it.
        std::mutex uploadMutex;

        // The buffers are replaced when they grow: written under both
        // `uploadMutex` and `lock`, so either one is enough to read them.
        skr::Arc<Buffer> vertexBuffer;
        std::uint32_t    vertexOffset = 0;

        skr::Arc<Buffer> indexBuffer;
        std::uint32_t    indexOffset = 0;

        // Guards `meshes`, `meshLods` and recycled-slot draining.
        mutable SpinLock lock;
        // Bumped on every change to the GPU mesh table.
        std::atomic<std::uint64_t> revision { 0 };
        // Slot index is the GPU mesh index (MeshInfo table, draw meshId).
        SlotMap<Mesh, MeshHandle> meshes { "MeshPool: mesh slots", 0 };
        std::vector<MeshLodInfo>  meshLods;
        // Released mesh slots wait until the device retires draws that may
        // still read the old MeshInfo.
        skr::Arc<SlotRecycleQueue> recycled = skr::MakeArc<SlotRecycleQueue>();

        Impl(skr::Arc<Device>                inDevice,
             skr::Arc<PhysicalDevice>        inPhysicalDevice,
             skr::Arc<CommandPool>           inCommandPool,
             skr::Arc<skr::Logger<MeshPool>> inLogger,
             skr::Arc<MaterialPool>          inMaterialPool,
             skr::Arc<TexturePool>           inTexturePool) :
            device(std::move(inDevice)),
            physicalDevice(std::move(inPhysicalDevice)),
            commandPool(std::move(inCommandPool)), logger(std::move(inLogger)),
            materialPool(std::move(inMaterialPool)),
            texturePool(std::move(inTexturePool))
        {
            stagingBuffers.reserve(64);
            // Filled only through staging copies: keep them in VRAM.
            vertexBuffer =
                BufferBuilder(device)
                    .SetSize(MinVertexBufferSize)
                    .SetUsage(BufferUsage::Vertex)
                    .SetDeviceLocal()
                    .Build();
            indexBuffer = BufferBuilder(device)
                              .SetSize(MinIndexBufferSize)
                              .SetUsage(BufferUsage::Index)
                              .SetDeviceLocal()
                              .Build();
            device->SetObjectName(vertexBuffer->Get(),
                                  "MeshPool vertex buffer");
            device->SetObjectName(indexBuffer->Get(), "MeshPool index buffer");
        }

        skr::Arc<Buffer> createStagingBuffer(std::uint32_t size)
        {
            const auto bufferSize = (size / MegaBytes + 4) * MegaBytes;
            auto       stagingBuffer =
                BufferBuilder(device)
                    .SetSize(bufferSize)
                    .SetUsage(BufferUsage::Staging)
                    .Build();
            stagingBuffers.push_back(stagingBuffer);
            return stagingBuffer;
        }

        skr::Arc<Buffer> queryStagingBuffer(std::uint32_t size)
        {
            for (auto stagingBuffer : stagingBuffers)
            {
                if (stagingBuffer->GetSize() >= size)
                    return stagingBuffer;
            }
            return createStagingBuffer(size);
        }

        /// Caller holds `uploadMutex`. Waits for the GPU copy.
        void growBuffer(skr::Arc<Buffer>& buffer, std::uint32_t& usedBytes,
                        std::uint32_t neededExtra, BufferUsage usage,
                        std::uint32_t minSize, const char* label)
        {
            const auto need = usedBytes + neededExtra;
            if (buffer && buffer->GetSize() >= need)
                return;

            auto newSize =
                buffer ? static_cast<std::uint32_t>(buffer->GetSize())
                       : minSize;
            while (newSize < need)
                newSize = std::max(newSize * 2u, minSize);

            auto newBuffer =
                BufferBuilder(device)
                    .SetSize(newSize)
                    .SetUsage(usage)
                    .SetDeviceLocal()
                    .Build();
            device->SetObjectName(newBuffer->Get(), label);

            if (buffer && usedBytes > 0)
            {
                constexpr auto beginInfo =
                    vk::CommandBufferBeginInfo().setFlags(
                        vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
                const auto cmd = commandPool->CreateCommandBuffer();
                cmd.begin(beginInfo);
                const auto region =
                    vk::BufferCopy().setSrcOffset(0).setDstOffset(0).setSize(
                        usedBytes);
                cmd.copyBuffer(buffer->Get(), newBuffer->Get(), 1, &region);
                cmd.end();
                const auto submit = vk::SubmitInfo()
                                        .setCommandBufferCount(1)
                                        .setPCommandBuffers(&cmd);
                device->SubmitAndWait(device->GetTransferQueue(), submit);
                commandPool->FreeCommandBuffer(cmd);
            }

            // Both buffers hold the live meshes, so a frame being recorded may
            // use either. The old one is retired outside the spin lock.
            SpinLockGuard guard(lock);
            buffer.swap(newBuffer);
        }

        /// Geometry of one mesh to upload. The data outlives the call.
        struct MeshSource
        {
            std::span<const Vertex>                     vertices;
            std::span<const std::vector<std::uint32_t>> lods;
            bool                                        inflateAabb = false;
            std::span<const float> screenSizes {}; ///< per LOD, may be empty

            [[nodiscard]] std::uint64_t Bytes() const
            {
                std::uint64_t bytes = vertices.size_bytes();
                for (const auto& lod : lods)
                    bytes += lod.size() * sizeof(std::uint32_t);
                return bytes;
            }
        };

        /// Any thread. Returns once the GPU has the geometry.
        std::vector<MeshHandle> createMeshes(
            const std::span<const MeshSource> sources)
        {
            std::vector<MeshHandle> handles;
            handles.reserve(sources.size());
            for (std::size_t first = 0; first < sources.size();)
            {
                std::uint64_t bytes = sources[first].Bytes();
                std::size_t   end   = first + 1;
                while (end < sources.size() &&
                       bytes + sources[end].Bytes() <= MeshBatchSize)
                    bytes += sources[end++].Bytes();
                uploadBatch(sources.subspan(first, end - first), handles);
                first = end;
            }
            return handles;
        }

        MeshHandle createMesh(const std::vector<Vertex>& vertices,
                              std::span<const std::vector<std::uint32_t>> lods,
                              const bool inflateAabb = false)
        {
            const MeshSource source { vertices, lods, inflateAabb };
            return createMeshes({ &source, 1 }).front();
        }

        /// One transfer submit for all of `sources`.
        void uploadBatch(const std::span<const MeshSource> sources,
                         std::vector<MeshHandle>&          handles)
        {
            // Everything that needs no lock comes first.
            using Lods = std::vector<std::span<const std::uint32_t>>;
            std::vector<Lods>               lodsOf(sources.size());
            std::vector<std::vector<float>> sizesOf(sources.size());
            std::uint32_t                   vertexBytes = 0;
            std::uint32_t                   indexBytes  = 0;
            for (std::size_t i = 0; i < sources.size(); ++i)
            {
                for (std::size_t n = 0; n < sources[i].lods.size(); ++n)
                {
                    const auto& lod = sources[i].lods[n];
                    if (lod.empty())
                        continue;
                    lodsOf[i].emplace_back(lod);
                    sizesOf[i].push_back(n < sources[i].screenSizes.size()
                                             ? sources[i].screenSizes[n]
                                             : 0.0f);
                    indexBytes += static_cast<std::uint32_t>(
                        lod.size() * sizeof(std::uint32_t));
                    if (lodsOf[i].size() >= kMaxLodsPerMesh)
                        break;
                }
                if (lodsOf[i].empty())
                    lodsOf[i].emplace_back();
                vertexBytes += static_cast<std::uint32_t>(
                    sources[i].vertices.size_bytes());

                logger->LogTrace(
                    "Creating mesh with {} vertices, {} LOD(s), LOD0 "
                    "indices={}.",
                    sources[i].vertices.size(), lodsOf[i].size(),
                    lodsOf[i].front().size());
            }

            std::vector<Mesh> records(sources.size());
            for (std::size_t i = 0; i < sources.size(); ++i)
                describe(sources[i], records[i]);

            std::scoped_lock uploadGuard(uploadMutex);
            growBuffer(vertexBuffer, vertexOffset, vertexBytes,
                       BufferUsage::Vertex, MinVertexBufferSize,
                       "MeshPool vertex buffer");
            growBuffer(indexBuffer, indexOffset, indexBytes, BufferUsage::Index,
                       MinIndexBufferSize, "MeshPool index buffer");
            if (vertexBytes + indexBytes > 0)
                copyBatch(sources, lodsOf, vertexBytes, indexBytes);

            SpinLockGuard guard(lock);
            recycled->Drain([this](const std::uint32_t index) {
                meshes.Recycle(index);
            });
            for (std::size_t i = 0; i < sources.size(); ++i)
            {
                auto& mesh              = records[i];
                mesh.vertexBufferOffset = vertexOffset;
                mesh.indexBufferOffset  = indexOffset;
                mesh.firstIndex         = indexOffset / kIndexBytes;
                mesh.vertexOffset       = static_cast<std::int32_t>(
                    vertexOffset / static_cast<std::uint32_t>(sizeof(Vertex)));
                mesh.indexCount =
                    static_cast<std::uint32_t>(lodsOf[i].front().size());
                mesh.lodCount = static_cast<std::uint32_t>(lodsOf[i].size());
                mesh.lodBase  = static_cast<std::uint32_t>(meshLods.size());
                for (std::size_t n = 0; n < lodsOf[i].size(); ++n)
                {
                    const auto count =
                        static_cast<std::uint32_t>(lodsOf[i][n].size());
                    meshLods.push_back(MeshLodInfo {
                        .indexCount   = count,
                        .firstIndex   = indexOffset / kIndexBytes,
                        .vertexOffset = mesh.vertexOffset,
                        .screenSize =
                            n < sizesOf[i].size() ? sizesOf[i][n] : 0.0f,
                    });
                    indexOffset += count * kIndexBytes;
                }
                vertexOffset += static_cast<std::uint32_t>(
                    sources[i].vertices.size_bytes());
                handles.push_back(meshes.Insert(mesh));
            }
            ++revision;
        }

        bool updateMesh(const MeshHandle                            handle,
                        const std::vector<Vertex>&                  vertices,
                        std::span<const std::vector<std::uint32_t>> lods)
        {
            std::scoped_lock uploadGuard(uploadMutex);

            Mesh                       record;
            std::vector<std::uint32_t> firstIndices;
            {
                SpinLockGuard guard(lock);
                const auto*   found = meshes.Find(handle);
                if (found == nullptr || found->vertexCount != vertices.size() ||
                    found->lodCount != lods.size())
                    return false;
                record = *found;
                for (std::uint32_t i = 0; i < record.lodCount; ++i)
                {
                    const auto& range = meshLods[record.lodBase + i];
                    if (range.indexCount != lods[i].size())
                        return false;
                    firstIndices.push_back(range.firstIndex);
                }
            }

            const auto vertexBytes =
                static_cast<std::uint32_t>(vertices.size() * sizeof(Vertex));
            std::uint32_t indexBytes = 0;
            for (const auto& lod : lods)
                indexBytes +=
                    static_cast<std::uint32_t>(lod.size()) * kIndexBytes;

            const auto staging = queryStagingBuffer(vertexBytes + indexBytes);
            staging->Copy(vertices.data(), vertexBytes, 0);
            std::uint64_t at = vertexBytes;
            for (const auto& lod : lods)
            {
                staging->Copy(lod.data(), lod.size() * kIndexBytes, at);
                at += lod.size() * kIndexBytes;
            }

            // Frames in flight may still read the old geometry: the copy is
            // then recorded in the next frame instead of submitted now.
            if (!device->IsGraphicsIdle())
            {
                device->Write(*vertexBuffer, vertices.data(), vertexBytes,
                              record.vertexBufferOffset);
                for (std::size_t i = 0; i < lods.size(); ++i)
                {
                    if (lods[i].empty())
                        continue;
                    device->Write(*indexBuffer, lods[i].data(),
                                  lods[i].size() * kIndexBytes,
                                  std::uint64_t(firstIndices[i]) * kIndexBytes);
                }
                return finishUpdate(handle, vertices, record.skinned, record);
            }
            device->DiscardWrites(*vertexBuffer, record.vertexBufferOffset,
                                  vertexBytes);
            for (std::size_t i = 0; i < lods.size(); ++i)
                device->DiscardWrites(
                    *indexBuffer, std::uint64_t(firstIndices[i]) * kIndexBytes,
                    lods[i].size() * kIndexBytes);

            const auto cmd = commandPool->CreateCommandBuffer();
            cmd.begin(vk::CommandBufferBeginInfo().setFlags(
                vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
            const auto vertexRegion =
                vk::BufferCopy()
                    .setSrcOffset(0)
                    .setSize(vertexBytes)
                    .setDstOffset(record.vertexBufferOffset);
            cmd.copyBuffer(staging->Get(), vertexBuffer->Get(), 1,
                           &vertexRegion);
            at = vertexBytes;
            for (std::size_t i = 0; i < lods.size(); ++i)
            {
                const auto size = lods[i].size() * kIndexBytes;
                if (size == 0)
                    continue;
                const auto region =
                    vk::BufferCopy()
                        .setSrcOffset(at)
                        .setSize(size)
                        .setDstOffset(
                            std::uint64_t(firstIndices[i]) * kIndexBytes);
                cmd.copyBuffer(staging->Get(), indexBuffer->Get(), 1, &region);
                at += size;
            }
            cmd.end();
            device->SubmitAndWait(
                device->GetTransferQueue(),
                vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(
                    &cmd));
            commandPool->FreeCommandBuffer(cmd);

            return finishUpdate(handle, vertices, record.skinned, record);
        }

        /// Caller holds `uploadMutex`.
        bool finishUpdate(const MeshHandle           handle,
                          const std::vector<Vertex>& vertices,
                          const bool skinned, Mesh& record)
        {
            const MeshSource source { vertices, {}, skinned };
            describe(source, record);

            SpinLockGuard guard(lock);
            if (auto* found = meshes.Find(handle))
            {
                found->aabbMin = record.aabbMin;
                found->aabbMax = record.aabbMax;
                ++revision;
            }
            return true;
        }

        static constexpr auto kIndexBytes =
            static_cast<std::uint32_t>(sizeof(std::uint32_t));

        /// Caller holds `uploadMutex`. Vertices of every source, then the
        /// indices, go to the end of the used ranges.
        void copyBatch(
            const std::span<const MeshSource> sources,
            const std::span<const std::vector<std::span<const std::uint32_t>>>
                                lodsOf,
            const std::uint32_t vertexBytes, const std::uint32_t indexBytes)
        {
            const auto staging   = queryStagingBuffer(vertexBytes + indexBytes);
            std::uint64_t at     = 0;
            const auto    append = [&](const auto data) {
                if (data.empty())
                    return;
                staging->Copy(data.data(), data.size_bytes(), at);
                at += data.size_bytes();
            };
            for (const auto& source : sources)
                append(source.vertices);
            for (const auto& lods : lodsOf)
                for (const auto lod : lods)
                    append(lod);

            constexpr auto beginInfo = vk::CommandBufferBeginInfo().setFlags(
                vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
            const auto commandBuffer = commandPool->CreateCommandBuffer();
            commandBuffer.begin(beginInfo);
            if (vertexBytes > 0)
            {
                const auto region =
                    vk::BufferCopy()
                        .setSrcOffset(0)
                        .setSize(vertexBytes)
                        .setDstOffset(vertexOffset);
                commandBuffer.copyBuffer(
                    staging->Get(), vertexBuffer->Get(), 1, &region);
            }
            if (indexBytes > 0)
            {
                const auto region =
                    vk::BufferCopy()
                        .setSrcOffset(vertexBytes)
                        .setSize(indexBytes)
                        .setDstOffset(indexOffset);
                commandBuffer.copyBuffer(
                    staging->Get(), indexBuffer->Get(), 1, &region);
            }
            commandBuffer.end();
            const auto submitInfo =
                vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(
                    &commandBuffer);
            device->SubmitAndWait(device->GetTransferQueue(), submitInfo);
            commandPool->FreeCommandBuffer(commandBuffer);
        }

        /// The fields that do not depend on where the mesh is stored.
        static void describe(const MeshSource& source, Mesh& mesh)
        {
            Vec3 aabbMin(0.0f);
            Vec3 aabbMax(0.0f);
            if (!source.vertices.empty())
            {
                aabbMin = aabbMax = source.vertices.front().position;
                for (const auto& v : source.vertices)
                {
                    aabbMin = Min(aabbMin, v.position);
                    aabbMax = Max(aabbMax, v.position);
                }
                if (source.inflateAabb)
                {
                    const Vec3  center = 0.5f * (aabbMin + aabbMax);
                    const float radius = Length(0.5f * (aabbMax - aabbMin));
                    aabbMin            = center - Vec3(radius);
                    aabbMax            = center + Vec3(radius);
                }
            }
            mesh.aabbMin = aabbMin;
            mesh.aabbMax = aabbMax;
            mesh.skinned = source.inflateAabb;
            mesh.vertexCount =
                static_cast<std::uint32_t>(source.vertices.size());
        }

        MeshHandle createMesh(const std::vector<Vertex>&        vertices,
                              const std::vector<std::uint32_t>& indicesIn,
                              const MeshLodBuildOptions&        lodOptions)
        {
            const auto lods =
                BuildMeshLodIndexSets(vertices, indicesIn, lodOptions);
            return createMesh(vertices, lods);
        }

        void logWarnings(const MeshLodSet& set) const
        {
            for (const auto& warning : set.warnings)
                logger->LogWarning("MeshPool: {}", warning);
        }

        /// Invalid handle when the chain cannot be built.
        MeshHandle createMesh(const std::vector<Vertex>&        vertices,
                              const std::vector<std::uint32_t>& indices,
                              const std::span<const MeshLod>    chain)
        {
            const auto set = BuildMeshLodSet(vertices, indices, chain);
            if (!set)
            {
                logger->LogError("MeshPool::CreateMesh: {}", set.error());
                return {};
            }
            logWarnings(*set);
            const MeshSource source { set->vertices, set->lods, false,
                                      set->screenSizes };
            return createMeshes({ &source, 1 }).front();
        }

        /// CPU only: vertex and LOD0 index data for one aiMesh.
        static PreparedSubmesh buildStaticSubmesh(const aiMesh* mesh)
        {
            PreparedSubmesh out;

            for (auto i = 0u; i < mesh->mNumVertices; ++i)
            {
                const auto& aVertex  = mesh->mVertices[i];
                const auto& aNormal  = mesh->mNormals[i];
                const auto& aTangent = mesh->HasTangentsAndBitangents()
                                           ? mesh->mTangents[i]
                                           : aiVector3D(1, 0, 0);
                const auto  aTextCoord =
                    mesh->HasTextureCoords(0) ? mesh->mTextureCoords[0][i]
                                              : aiVector3D(0, 0, 0);

                aiColor3D aColor(1.0, 1.0, 1.0);
                if (mesh->HasVertexColors(0))
                {
                    const auto& vc = mesh->mColors[0][i];
                    aColor         = aiColor3D(vc.r, vc.g, vc.b);
                }

                out.vertices.push_back(Vertex {
                    .position = Vec3(aVertex.x, aVertex.y, aVertex.z),
                    .color    = Vec3(aColor.r, aColor.g, aColor.b),
                    .normal   = Vec3(aNormal.x, aNormal.y, aNormal.z),
                    .tangent  = Vec3(aTangent.x, aTangent.y, aTangent.z),
                    .texCoord = Vec2(aTextCoord.x, aTextCoord.y),
                });
            }

            for (auto i = 0u; i < mesh->mNumFaces; ++i)
            {
                const auto& face = mesh->mFaces[i];
                for (auto j = 0u; j < face.mNumIndices; ++j)
                    out.indices.push_back(face.mIndices[j]);
            }

            ComputeTangentSigns(out.vertices, out.indices);
            return out;
        }

        std::unique_ptr<PreparedModel::Impl> readStaticFile(
            const std::string& path) const
        {
            auto model = std::make_unique<PreparedModel::Impl>();
            // Without KEEP_HIERARCHY, PreTransformVertices collapses every
            // submesh into one — Blend materials (e.g. lamp bulb) cannot be
            // assigned and disappear into the opaque body draw.
            model->importer.SetPropertyBool(
                AI_CONFIG_PP_PTV_KEEP_HIERARCHY, true);
            model->scene = model->importer.ReadFile(path, kAssimpStaticFlags);
            model->directory = normalizeSlashes(parentDirectory(path));
            return model;
        }

        std::unique_ptr<PreparedModel::Impl> readStaticMemory(
            std::span<const std::byte> data,
            const std::string&         formatHint) const
        {
            if (data.empty())
            {
                logger->LogError("Failed loading model from memory: no data");
                return nullptr;
            }
            auto model = std::make_unique<PreparedModel::Impl>();
            model->importer.SetPropertyBool(
                AI_CONFIG_PP_PTV_KEEP_HIERARCHY, true);
            model->scene = model->importer.ReadFileFromMemory(
                data.data(), data.size(), kAssimpStaticFlags,
                formatHint.c_str());
            // Directory stays empty: external texture paths cannot be
            // resolved without a file location.
            return model;
        }

        std::unique_ptr<PreparedModel::Impl> finishPrepare(
            std::unique_ptr<PreparedModel::Impl> model,
            const std::string& label, const MeshLodBuildOptions& lodOptions,
            const std::span<const MeshLod> chain = {})
        {
            if (!model)
                return nullptr;
            const aiScene* scene = model->scene;
            if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE ||
                !scene->mRootNode)
            {
                logger->LogError("Failed loading model {}: {}", label,
                                 model->importer.GetErrorString());
                return nullptr;
            }

            walkSceneSubmeshes(
                scene, [&](const aiMesh* mesh, const unsigned materialIndex) {
                    auto submesh          = buildStaticSubmesh(mesh);
                    submesh.materialIndex = materialIndex;
                    model->submeshes.push_back(std::move(submesh));
                });

            // Foliage weights come from geometry, before any LOD or lock
            // work. A model without leaves is marked static as a whole.
            bool anyLeaves = false;
            for (auto& submesh : model->submeshes)
            {
                const auto stats =
                    AnalyzeFoliage(submesh.vertices, submesh.indices);
                anyLeaves = anyLeaves || stats.HasLeaves();
            }
            if (!anyLeaves)
            {
                for (auto& submesh : model->submeshes)
                    MarkFoliageStatic(submesh.vertices);
            }

            if (!chain.empty())
            {
                if (!buildChain(*model, label, chain, anyLeaves))
                    return nullptr;
                logger->LogTrace("Prepared {} submesh(es) from {}",
                                 model->submeshes.size(), label);
                return model;
            }

            // After the walk: shared borders need every submesh.
            const auto locks =
                submeshLocks<PreparedSubmesh>(model->submeshes, lodOptions);
            for (std::size_t i = 0; i < model->submeshes.size(); ++i)
            {
                auto& submesh = model->submeshes[i];
                submesh.lods  = BuildMeshLodIndexSets(
                    submesh.vertices, submesh.indices, lodOptions, locks[i]);
                submesh.indices = {};
            }

            logger->LogTrace("Prepared {} submesh(es) from {}",
                             model->submeshes.size(), label);
            return model;
        }

        /// Parts of a File level, with their material names.
        struct LodFileParts
        {
            std::vector<PreparedSubmesh> submeshes;
            std::vector<std::string>     materials;
        };

        static std::string materialName(const aiScene* scene,
                                        const unsigned index)
        {
            return index < scene->mNumMaterials
                       ? scene->mMaterials[index]->GetName().C_Str()
                       : "";
        }

        std::optional<LodFileParts> readLodFile(const std::string& path,
                                                const bool hasLeaves) const
        {
            const auto  file  = readStaticFile(path);
            const auto* scene = file->scene;
            if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE ||
                !scene->mRootNode)
            {
                logger->LogError("Failed loading LOD file {}: {}", path,
                                 file->importer.GetErrorString());
                return std::nullopt;
            }

            LodFileParts parts;
            walkSceneSubmeshes(scene, [&](const aiMesh*  mesh,
                                          const unsigned materialIndex) {
                auto submesh = buildStaticSubmesh(mesh);
                // Same foliage data as LOD0, so both move alike.
                if (hasLeaves)
                    AnalyzeFoliage(submesh.vertices, submesh.indices);
                else
                    MarkFoliageStatic(submesh.vertices);
                parts.submeshes.push_back(std::move(submesh));
                parts.materials.push_back(materialName(scene, materialIndex));
            });
            return parts;
        }

        /// Replaces the automatic LODs of every submesh with `chain`.
        bool buildChain(PreparedModel::Impl& model, const std::string& label,
                        const std::span<const MeshLod> chain,
                        const bool                     hasLeaves) const
        {
            const auto fail = [&](const std::string& reason) {
                logger->LogError("Failed building LODs of {}: {}", label,
                                 reason);
                return false;
            };

            std::vector<std::string> materials;
            for (const auto& submesh : model.submeshes)
                materials.push_back(
                    materialName(model.scene, submesh.materialIndex));

            std::vector<std::vector<MeshLod>> chains(
                model.submeshes.size(),
                std::vector<MeshLod>(chain.begin(), chain.end()));
            for (std::size_t level = 0; level < chain.size(); ++level)
            {
                if (std::holds_alternative<MeshLodGeometry>(
                        chain[level].source) &&
                    model.submeshes.size() > 1)
                    return fail("Geometry levels cannot tell the parts of a "
                                "model apart; use File");

                const auto* file =
                    std::get_if<MeshLodFile>(&chain[level].source);
                if (file == nullptr)
                    continue;
                auto parts = readLodFile(file->path, hasLeaves);
                if (!parts)
                    return false;
                const auto match =
                    detail::MatchLodParts(materials, parts->materials);
                if (!match)
                    return fail(file->path + ": " + match.error());
                for (std::size_t i = 0; i < model.submeshes.size(); ++i)
                {
                    auto& part              = parts->submeshes[(*match)[i]];
                    chains[i][level].source = MeshLodGeometry {
                        std::move(part.vertices), std::move(part.indices)
                    };
                }
            }

            const bool simplifies =
                std::ranges::any_of(chain, [](const MeshLod& level) {
                    return std::holds_alternative<MeshLodSimplify>(
                        level.source);
                });
            const auto locks = submeshLocks<PreparedSubmesh>(
                model.submeshes, { .enabled = simplifies });

            for (std::size_t i = 0; i < model.submeshes.size(); ++i)
            {
                auto& submesh = model.submeshes[i];
                auto  set     = BuildMeshLodSet(
                    submesh.vertices, submesh.indices, chains[i], locks[i]);
                if (!set)
                    return fail(set.error());
                logWarnings(*set);
                submesh.vertices    = std::move(set->vertices);
                submesh.lods        = std::move(set->lods);
                submesh.screenSizes = std::move(set->screenSizes);
                submesh.indices     = {};
            }

            if (std::holds_alternative<MeshLodImpostor>(chain.back().source))
                model.impostor = chain.back();
            return true;
        }

        /// One lock list per submesh; all empty when locking does not apply.
        template <typename Submesh>
        static std::vector<std::vector<std::uint8_t>> submeshLocks(
            std::span<const Submesh>   submeshes,
            const MeshLodBuildOptions& options)
        {
            if (!options.enabled || !options.lockSubmeshBorders ||
                submeshes.size() < 2)
                return std::vector<std::vector<std::uint8_t>>(submeshes.size());

            std::vector<std::span<const Vertex>> parts;
            for (const auto& submesh : submeshes)
                parts.emplace_back(submesh.vertices);
            return BuildSharedVertexLocks(parts);
        }

        /// GPU step: materials, textures and mesh LODs for a prepared model.
        std::vector<ModelSubmesh> commitModel(PreparedModel::Impl& model)
        {
            const auto materials =
                importAllMaterials(model.scene, model.directory);
            std::vector<MeshSource> sources;
            sources.reserve(model.submeshes.size());
            for (const auto& submesh : model.submeshes)
                sources.push_back({ submesh.vertices, submesh.lods, false,
                                    submesh.screenSizes });
            const auto handles = createMeshes(sources);

            auto submeshes = std::vector<ModelSubmesh>();
            submeshes.reserve(model.submeshes.size());
            for (std::size_t i = 0; i < handles.size(); ++i)
            {
                const auto index = model.submeshes[i].materialIndex;
                submeshes.push_back(ModelSubmesh {
                    handles[i], index < materials.size() ? materials[index]
                                                         : MaterialHandle {} });
            }

            logger->LogTrace("Loaded {} submesh(es)", submeshes.size());
            return submeshes;
        }

        static std::string parentDirectory(const std::string& path)
        {
            const auto pos = path.find_last_of("/\\");
            if (pos == std::string::npos)
                return ".";
            return path.substr(0, pos);
        }

        static std::string normalizeSlashes(std::string path)
        {
            for (auto& c : path)
            {
                if (c == '\\')
                    c = '/';
            }
            return path;
        }

        static bool tryTexturePath(const aiMaterial* mat, aiTextureType type,
                                   aiString& out)
        {
            return mat->GetTextureCount(type) > 0 &&
                   mat->GetTexture(type, 0, &out) == AI_SUCCESS &&
                   out.length > 0;
        }

        std::optional<TextureHandle> loadAssimpTexture(
            const aiScene* scene, const std::string& directory,
            const aiString&                                 texPath,
            std::unordered_map<std::string, TextureHandle>& cache,
            const TextureColorSpace                         colorSpace)
        {
            const std::string source = texPath.C_Str();
            if (source.empty())
                return std::nullopt;
            // The same image may be wanted as color and as data.
            const std::string key = colorSpace == TextureColorSpace::Srgb
                                        ? source + "|srgb"
                                        : source;

            if (const auto it = cache.find(key); it != cache.end())
                return it->second;

            TextureHandle id {};
            const auto*   embedded = scene->GetEmbeddedTexture(texPath.C_Str());
            if (embedded)
            {
                if (embedded->mHeight == 0)
                {
                    const auto bytes = std::span<const std::byte>(
                        reinterpret_cast<const std::byte*>(embedded->pcData),
                        embedded->mWidth);
                    const auto decoded =
                        texturePool->CreateTextureFromEncodedMemory(
                            bytes, colorSpace);
                    if (!decoded)
                    {
                        logger->LogError("Failed decoding embedded texture {}",
                                         key);
                        return std::nullopt;
                    }
                    id = *decoded;
                }
                else
                {
                    const auto                w = embedded->mWidth;
                    const auto                h = embedded->mHeight;
                    std::vector<std::uint8_t> rgba(
                        static_cast<size_t>(w) * h * 4);
                    for (unsigned i = 0; i < w * h; ++i)
                    {
                        const auto& texel = embedded->pcData[i];
                        rgba[i * 4 + 0]   = texel.r;
                        rgba[i * 4 + 1]   = texel.g;
                        rgba[i * 4 + 2]   = texel.b;
                        rgba[i * 4 + 3]   = texel.a;
                    }
                    id = texturePool->CreateTextureFromMemory(
                        rgba.data(), w, h, 4, 0, colorSpace);
                }
            }
            else
            {
                if (directory.empty())
                {
                    logger->LogWarning(
                        "Skipping external texture '{}': memory imports "
                        "resolve only embedded textures",
                        key);
                    return std::nullopt;
                }
                auto       file = normalizeSlashes(source);
                const bool absolute =
                    file.size() >= 2 && (file[0] == '/' || file[1] == ':');
                if (!absolute)
                    file = directory + "/" + file;
                const auto loaded =
                    texturePool->CreateTextureFromFile(file, colorSpace);
                if (!loaded)
                    return std::nullopt;
                id = *loaded;
            }

            cache.emplace(key, id);
            return id;
        }

        std::optional<TextureHandle> loadFirstTexture(
            const aiMaterial* mat, const aiScene* scene,
            const std::string&                              directory,
            std::initializer_list<aiTextureType>            types,
            std::unordered_map<std::string, TextureHandle>& cache,
            aiString*         matchedPath = nullptr,
            TextureColorSpace colorSpace  = TextureColorSpace::Linear)
        {
            aiString path;
            for (auto type : types)
            {
                if (!tryTexturePath(mat, type, path))
                    continue;
                auto id = loadAssimpTexture(
                    scene, directory, path, cache, colorSpace);
                if (id)
                {
                    if (matchedPath)
                        *matchedPath = path;
                    return id;
                }
                logger->LogWarning("Failed loading material texture '{}'",
                                   path.C_Str());
            }
            return std::nullopt;
        }

        MaterialHandle importAssimpMaterial(
            const aiMaterial* mat, const aiScene* scene,
            const std::string&                              directory,
            std::unordered_map<std::string, TextureHandle>& cache)
        {
            // Values the mapping below reads back are kept as locals; the
            // rest go straight into the builder at the end.
            std::optional<TextureHandle> albedo;
            std::optional<TextureHandle> roughness;
            std::optional<TextureHandle> metalness;
            MaterialFlags                flags = MaterialFlags::ReceiveShadow;
            AlphaMode                    alphaMode = AlphaMode::Opaque;
            std::optional<float>         metalnessFactor;
            float                        aoFactor           = 1.f;
            float                        alphaCutoff        = 0.f;
            float                        clearcoat          = 0.f;
            float                        clearcoatRoughness = 0.03f;
            float                        transmission       = 0.f;
            float                        ior                = 1.5f;
            float                        thickness          = 0.f;
            Vec3                         attenuationColor { 1.f, 1.f, 1.f };
            float                        attenuationDistance = 0.f;
            float                        specularWeight      = 1.f;
            Vec4                         albedoFactor { 1.f, 1.f, 1.f, 1.f };
            float                        roughnessFactor = 1.f;
            std::optional<Vec3>          emissiveFactor;

            const auto normal = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_NORMALS, aiTextureType_NORMAL_CAMERA,
                  aiTextureType_HEIGHT },
                cache);
            const auto emissive = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_EMISSIVE, aiTextureType_EMISSION_COLOR }, cache,
                nullptr, TextureColorSpace::Srgb);
            const auto occlusion = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_AMBIENT_OCCLUSION, aiTextureType_LIGHTMAP,
                  aiTextureType_AMBIENT },
                cache);
            albedo = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE }, cache,
                nullptr, TextureColorSpace::Srgb);

            aiString metalPath;
            aiString roughPath;
            auto     metalTex = loadFirstTexture(
                mat, scene, directory, { aiTextureType_METALNESS }, cache,
                &metalPath);
            aiString roughPathOnly;
            auto     roughTex = loadFirstTexture(
                mat, scene, directory, { aiTextureType_DIFFUSE_ROUGHNESS },
                cache, &roughPathOnly);
            if (!roughTex)
            {
                roughTex = loadFirstTexture(
                    mat, scene, directory, { aiTextureType_SHININESS }, cache,
                    &roughPath);
                if (roughTex)
                {
                    logger->LogWarning(
                        "Material uses legacy shininess map as roughness");
                }
            }
            else
            {
                roughPath = roughPathOnly;
            }
            auto packedTex = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_GLTF_METALLIC_ROUGHNESS }, cache);

            const auto samePacked = metalTex && roughTex &&
                                    normalizeSlashes(metalPath.C_Str()) ==
                                        normalizeSlashes(roughPath.C_Str());
            if (packedTex)
            {
                SetFlag(flags, MaterialFlags::PackedMR, true);
                roughness = packedTex;
            }
            else if (samePacked || (metalTex && !roughTex))
            {
                SetFlag(flags, MaterialFlags::PackedMR, true);
                SetFlag(flags, MaterialFlags::PackedOcclusion, true);
                roughness = metalTex ? metalTex : roughTex;
            }
            else
            {
                roughness = roughTex;
                metalness = metalTex;
            }

            if (occlusion && roughness && *occlusion == *roughness)
                SetFlag(flags, MaterialFlags::PackedMR, true);

            if (!albedo)
            {
                albedo = loadFirstTexture(
                    mat, scene, directory, { aiTextureType_OPACITY }, cache,
                    nullptr, TextureColorSpace::Srgb);
            }

            aiColor4D base(1.f, 1.f, 1.f, 1.f);
            if (mat->Get(AI_MATKEY_BASE_COLOR, base) != AI_SUCCESS)
            {
                aiColor3D diffuse(1.f, 1.f, 1.f);
                if (mat->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse) == AI_SUCCESS)
                    base = aiColor4D(diffuse.r, diffuse.g, diffuse.b, 1.f);
            }
            albedoFactor = Vec4(base.r, base.g, base.b, base.a);

            float metallic = 0.f;
            if (mat->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS)
                metalnessFactor = metallic;

            float roughnessValue = 1.f;
            if (mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughnessValue) ==
                AI_SUCCESS)
                roughnessFactor = roughnessValue;

            aiColor3D emissiveColor(1.f, 1.f, 1.f);
            if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, emissiveColor) == AI_SUCCESS)
                emissiveFactor = { emissiveColor.r, emissiveColor.g,
                                   emissiveColor.b };

            float emissiveIntensity = 1.f;
            if (mat->Get(AI_MATKEY_EMISSIVE_INTENSITY, emissiveIntensity) ==
                AI_SUCCESS)
                emissiveFactor =
                    emissiveFactor.value_or(Vec3(1.0f)) * emissiveIntensity;

            float aoStrength = 1.f;
            if (mat->Get(AI_MATKEY_GLTF_TEXTURE_STRENGTH(
                             aiTextureType_AMBIENT_OCCLUSION, 0),
                         aoStrength) == AI_SUCCESS)
                aoFactor = aoStrength;

            float opacity = 1.f;
            mat->Get(AI_MATKEY_OPACITY, opacity);
            albedoFactor.w *= opacity;

            aiString alphaModeName;
            if (mat->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaModeName) == AI_SUCCESS)
            {
                const std::string mode = alphaModeName.C_Str();
                if (mode == "MASK")
                    alphaMode = AlphaMode::Mask;
                else if (mode == "BLEND")
                    alphaMode = AlphaMode::Blend;
            }
            else if (albedoFactor.w < 0.99f)
            {
                alphaMode = AlphaMode::Blend;
            }

            float cutoffValue = 0.5f;
            // assimp writes a cutoff for every glTF material: it only means
            // something on a masked one.
            if (alphaMode == AlphaMode::Mask)
            {
                mat->Get(AI_MATKEY_GLTF_ALPHACUTOFF, cutoffValue);
                alphaCutoff = cutoffValue;
            }

            int twoSided = 0;
            if (mat->Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS)
                SetFlag(flags, MaterialFlags::DoubleSided, twoSided != 0);

            int shading = 0;
            if (mat->Get(AI_MATKEY_SHADING_MODEL, shading) == AI_SUCCESS)
                SetFlag(flags, MaterialFlags::Unlit,
                        shading == aiShadingMode_Unlit);

            float clearcoatValue = 0.f;
            if (mat->Get(AI_MATKEY_CLEARCOAT_FACTOR, clearcoatValue) ==
                AI_SUCCESS)
                clearcoat = clearcoatValue;
            float coatRough = 0.03f;
            if (mat->Get(AI_MATKEY_CLEARCOAT_ROUGHNESS_FACTOR, coatRough) ==
                AI_SUCCESS)
                clearcoatRoughness = coatRough;

            float transmissionValue = 0.f;
            if (mat->Get(AI_MATKEY_TRANSMISSION_FACTOR, transmissionValue) ==
                AI_SUCCESS)
            {
                transmission = transmissionValue;
                // Masked glass too: the cutoff still cuts it out, and only
                // the translucent pass transmits.
                if (transmission > 1e-3f)
                    alphaMode = AlphaMode::Blend;
            }
            // Other formats write an index of 1 or a Phong "specular factor"
            // on ordinary surfaces, which would switch their reflection off:
            // on opaque ones only glTF's are read.
            const bool gltf =
                mat->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaModeName) == AI_SUCCESS;
            float iorValue = 1.5f;
            if ((gltf || transmission > 1e-3f) &&
                mat->Get(AI_MATKEY_REFRACTI, iorValue) == AI_SUCCESS)
                ior = iorValue;
            float specularValue = 1.f;
            if (gltf && mat->Get(AI_MATKEY_SPECULAR_FACTOR, specularValue) ==
                            AI_SUCCESS)
                specularWeight = specularValue;

            // KHR_materials_volume.
            mat->Get(AI_MATKEY_VOLUME_THICKNESS_FACTOR, thickness);
            float distance = 0.f;
            // An absent or infinite distance attenuates nothing.
            if (mat->Get(AI_MATKEY_VOLUME_ATTENUATION_DISTANCE, distance) ==
                    AI_SUCCESS &&
                distance > 0.f && distance < std::numeric_limits<float>::max())
            {
                aiColor3D color(1.f, 1.f, 1.f);
                mat->Get(AI_MATKEY_VOLUME_ATTENUATION_COLOR, color);
                attenuationColor    = { color.r, color.g, color.b };
                attenuationDistance = distance;
            }

            auto builder = MaterialBuilder(materialPool);
            builder.SetAlbedo(albedo)
                .SetNormal(normal)
                .SetRoughness(roughness)
                .SetEmissive(emissive)
                .SetMetalness(metalness)
                .SetOcclusion(occlusion)
                .SetAlbedoFactor(albedoFactor)
                .SetRoughnessFactor(roughnessFactor)
                .SetAoFactor(aoFactor)
                .SetAlphaCutoff(alphaCutoff)
                .SetAlphaMode(alphaMode)
                .SetClearcoat(clearcoat)
                .SetClearcoatRoughness(clearcoatRoughness)
                .SetTransmission(transmission)
                .SetTransmissionTexture(
                    loadFirstTexture(mat, scene, directory,
                                     { aiTextureType_TRANSMISSION }, cache))
                .SetIor(ior)
                .SetSpecularWeight(specularWeight)
                .SetThickness(thickness)
                .SetAttenuation(attenuationColor, attenuationDistance)
                .SetFlags(flags);
            if (metalnessFactor)
                builder.SetMetalnessFactor(*metalnessFactor);
            if (emissiveFactor)
                builder.SetEmissiveFactor(*emissiveFactor);
            return builder.Build();
        }

        std::vector<MaterialHandle> importAllMaterials(
            const aiScene* scene, const std::string& directory)
        {
            std::unordered_map<std::string, TextureHandle> textureCache;
            std::vector<MaterialHandle> materials(scene->mNumMaterials);
            for (unsigned i = 0; i < scene->mNumMaterials; ++i)
            {
                materials[i] = importAssimpMaterial(
                    scene->mMaterials[i], scene, directory, textureCache);
            }
            return materials;
        }

        template <typename Fn>
        static void walkSceneSubmeshes(const aiScene* scene, Fn&& fn)
        {
            const auto walk = [&](auto&& self, const aiNode* node) -> void {
                for (unsigned i = 0; i < node->mNumMeshes; ++i)
                {
                    const aiMesh* mesh = scene->mMeshes[node->mMeshes[i]];
                    fn(mesh, mesh->mMaterialIndex);
                }
                for (unsigned i = 0; i < node->mNumChildren; ++i)
                    self(self, node->mChildren[i]);
            };
            walk(walk, scene->mRootNode);
        }

        /// GPU step for a skinned import: materials, then one mesh per submesh.
        SkinnedModel commitSkinnedModel(PreparedSkinnedModel::Impl& prepared,
                                        MaterialImport              mode)
        {
            std::vector<MaterialHandle> materials;
            if (mode == MaterialImport::Load)
            {
                const auto directory =
                    normalizeSlashes(parentDirectory(prepared.path));
                materials = importAllMaterials(prepared.scene, directory);
            }

            SkinnedModel out = std::move(prepared.model);
            assert(out.submeshes.size() == prepared.meshes.size());
            using Data = std::remove_cvref_t<decltype(prepared.meshes.front())>;
            const auto locks =
                submeshLocks<Data>(prepared.meshes, prepared.lodOptions);
            std::vector<std::vector<std::vector<std::uint32_t>>> lods;
            std::vector<MeshSource>                              sources;
            lods.reserve(out.submeshes.size());
            sources.reserve(out.submeshes.size());
            for (std::size_t i = 0; i < out.submeshes.size(); ++i)
            {
                const auto& data = prepared.meshes[i];
                // An explicit chain was already built by the prepare step.
                lods.push_back(
                    data.lods.empty()
                        ? BuildMeshLodIndexSets(data.vertices, data.indices,
                                                prepared.lodOptions, locks[i])
                        : data.lods);
                // Skinned meshes get the inflated AABB: their bounds change
                // with the pose.
                sources.push_back(
                    { data.vertices, lods.back(), out.submeshes[i].skinned,
                      data.screenSizes });
            }
            const auto handles = createMeshes(sources);
            for (std::size_t i = 0; i < out.submeshes.size(); ++i)
            {
                auto&       submesh = out.submeshes[i];
                const auto& data    = prepared.meshes[i];
                submesh.mesh        = handles[i];
                submesh.material    = data.materialIndex < materials.size()
                                          ? materials[data.materialIndex]
                                          : MaterialHandle {};
            }
            prepared.meshes.clear();

            logger->LogTrace(
                "Loaded skinned model '{}' ({} submeshes, {} joints, {} clips)",
                prepared.path, out.submeshes.size(), out.skeleton.JointCount(),
                out.clips.size());
            return out;
        }

        void bindGeometry(const vk::CommandBuffer cb) const
        {
            constexpr vk::DeviceSize zeroOffset = 0;
            // A worker may replace the buffers meanwhile. Once read here the
            // old ones stay valid: they are retired after this recording.
            SpinLockGuard guard(lock);
            cb.bindVertexBuffers(0, 1, &vertexBuffer->Get(), &zeroOffset);
            cb.bindIndexBuffer(indexBuffer->Get(), 0, vk::IndexType::eUint32);
        }

        void draw(const skr::Arc<CommandPool>& commandPool, MeshHandle meshId)
        {
            Mesh mesh {};
            {
                SpinLockGuard guard(lock);
                const auto*   found = meshes.Find(meshId);
                if (found == nullptr)
                    return;
                mesh = *found;
            }
            bindGeometry(commandPool->GetCommandBuffer());
            commandPool->GetCommandBuffer().drawIndexed(
                mesh.indexCount, 1, mesh.firstIndex, mesh.vertexOffset, 0);
        }

        void drawInstanced(const skr::Arc<CommandPool>& commandPool,
                           MeshHandle meshId, size_t instanceCount,
                           size_t firstInstance)
        {
            Mesh mesh {};
            {
                SpinLockGuard guard(lock);
                const auto*   found = meshes.Find(meshId);
                if (found == nullptr)
                    return;
                mesh = *found;
            }
            bindGeometry(commandPool->GetCommandBuffer());
            commandPool->GetCommandBuffer().drawIndexed(
                mesh.indexCount, instanceCount, mesh.firstIndex,
                mesh.vertexOffset, firstInstance);
        }
    };

    MeshPool::MeshPool(const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mImpl(std::make_unique<Impl>(
            serviceProvider->GetService<Device>(),
            serviceProvider->GetService<PhysicalDevice>(),
            serviceProvider->GetService<CommandPoolBuilder>()
                ->SetCount(1)
                .Build(),
            serviceProvider->GetService<skr::Logger<MeshPool>>(),
            serviceProvider->GetService<MaterialPool>(),
            serviceProvider->GetService<TexturePool>()))
    {
        mImpl->meshes.SetGenerationBase(
            serviceProvider->GetService<DeviceEpoch>()->GenerationBase());
    }

    MeshPool::~MeshPool()
    {
        if (!mImpl)
            return;

        if (mImpl->device)
        {
            try
            {
                mImpl->device->WaitIdle();
            }
            catch (const std::exception& e)
            {
                // Expected after a device loss; the destructor must not throw.
                mImpl->logger->LogWarning(
                    "MeshPool: WaitIdle failed during shutdown: {}", e.what());
            }
            catch (...)
            {
                mImpl->logger->LogWarning(
                    "MeshPool: WaitIdle failed during shutdown");
            }
        }
    }

    MeshPool::MeshPool(MeshPool&&) noexcept            = default;
    MeshPool& MeshPool::operator=(MeshPool&&) noexcept = default;

    MeshHandle MeshPool::CreateMesh(const std::vector<Vertex>&        vertices,
                                    const std::vector<std::uint32_t>& indices,
                                    const MeshLodBuildOptions& lodOptions)
    {
        return MeshHandle { mImpl->createMesh(vertices, indices, lodOptions) };
    }

    MeshHandle MeshPool::CreateMesh(
        const std::vector<Vertex>&                  vertices,
        std::span<const std::vector<std::uint32_t>> lodIndexSets)
    {
        return MeshHandle { mImpl->createMesh(vertices, lodIndexSets) };
    }

    MeshHandle MeshPool::CreateMesh(const std::vector<Vertex>&        vertices,
                                    const std::vector<std::uint32_t>& indices,
                                    const std::span<const MeshLod>    lods)
    {
        if (lods.empty())
            return CreateMesh(vertices, indices);

        const auto mesh = mImpl->createMesh(vertices, indices, lods);
        if (mesh.IsValid() &&
            std::holds_alternative<MeshLodImpostor>(lods.back().source))
        {
            const ImpostorBakePart part {
                .mesh = mesh,
                .material =
                    std::get<MeshLodImpostor>(lods.back().source).material,
            };
            applyImpostorLevel({ &part, 1 }, lods.back());
        }
        return mesh;
    }

    MeshHandle MeshPool::CreateMesh(const std::vector<Vertex>&        vertices,
                                    const std::vector<std::uint32_t>& indices,
                                    const std::initializer_list<MeshLod> lods)
    {
        return CreateMesh(vertices, indices,
                          std::span<const MeshLod>(lods.begin(), lods.size()));
    }

    void MeshPool::applyImpostorLevel(
        const std::span<const ImpostorBakePart> parts, const MeshLod& level)
    {
        const auto& impostor = std::get<MeshLodImpostor>(level.source);
        const float size = level.screenSize > 0.0f ? level.screenSize : 24.0f;

        std::vector<MeshHandle> meshes;
        for (const auto& part : parts)
            meshes.push_back(part.mesh);

        ImpostorAtlas atlas = impostor.atlas;
        if (impostor.baker != nullptr)
        {
            if (std::ranges::any_of(parts, [](const auto& part) {
                    return !part.material.IsValid();
                }))
            {
                mImpl->logger->LogError(
                    "MeshPool: a baked impostor level needs a material");
                return;
            }
            auto baked = impostor.baker->Bake(parts, impostor.options);
            if (!baked)
                return;
            atlas = baked->atlas;
        }

        const bool set = SetImpostor(meshes, atlas, size);
        if (impostor.baker == nullptr)
            return;

        const std::vector textures { atlas.albedo, atlas.normalDepth,
                                     atlas.material };
        {
            SpinLockGuard guard(mImpl->lock);
            const auto*   mesh =
                set ? mImpl->meshes.Find(meshes.front()) : nullptr;
            if (mesh != nullptr && mesh->impostor != 0)
            {
                mImpl->impostors[mesh->impostor - 1].ownedTextures = textures;
                return;
            }
        }
        for (const auto texture : textures)
            mImpl->texturePool->Destroy(texture);
    }

    bool MeshPool::UpdateMesh(
        const MeshHandle mesh, const std::vector<Vertex>& vertices,
        const std::span<const std::vector<std::uint32_t>> lodIndexSets)
    {
        return mImpl->updateMesh(mesh, vertices, lodIndexSets);
    }

    PreparedModel MeshPool::PrepareModelFromFile(
        const std::string& path, const MeshLodBuildOptions& lodOptions) const
    {
        PreparedModel result;
        result.mImpl =
            mImpl->finishPrepare(mImpl->readStaticFile(path), path, lodOptions);
        return result;
    }

    PreparedModel MeshPool::PrepareModelFromMemory(
        const std::span<const std::byte> data, const std::string& formatHint,
        const MeshLodBuildOptions& lodOptions) const
    {
        PreparedModel result;
        result.mImpl =
            mImpl->finishPrepare(mImpl->readStaticMemory(data, formatHint),
                                 "memory." + formatHint, lodOptions);
        return result;
    }

    std::vector<ModelSubmesh> MeshPool::CommitModel(PreparedModel&& model)
    {
        if (!model.mImpl)
            return {};
        auto submeshes = mImpl->commitModel(*model.mImpl);
        if (model.mImpl->impostor)
        {
            std::vector<ImpostorBakePart> parts;
            for (const auto& submesh : submeshes)
                parts.push_back(
                    { .mesh = submesh.mesh, .material = submesh.material });
            if (!parts.empty())
                applyImpostorLevel(parts, *model.mImpl->impostor);
        }
        model.mImpl.reset();
        return submeshes;
    }

    std::vector<ModelSubmesh> MeshPool::CreateModelFromFile(
        const std::string& path, const MeshLodBuildOptions& lodOptions)
    {
        return CommitModel(PrepareModelFromFile(path, lodOptions));
    }

    std::vector<ModelSubmesh> MeshPool::CreateModelFromMemory(
        const std::span<const std::byte> data, const std::string& formatHint,
        const MeshLodBuildOptions& lodOptions)
    {
        return CommitModel(
            PrepareModelFromMemory(data, formatHint, lodOptions));
    }

    PreparedModel MeshPool::PrepareModelFromFile(
        const std::string& path, const std::span<const MeshLod> lods) const
    {
        PreparedModel result;
        result.mImpl =
            mImpl->finishPrepare(mImpl->readStaticFile(path), path, {}, lods);
        return result;
    }

    PreparedModel MeshPool::PrepareModelFromMemory(
        const std::span<const std::byte> data, const std::string& formatHint,
        const std::span<const MeshLod> lods) const
    {
        PreparedModel result;
        result.mImpl =
            mImpl->finishPrepare(mImpl->readStaticMemory(data, formatHint),
                                 "memory." + formatHint, {}, lods);
        return result;
    }

    std::vector<ModelSubmesh> MeshPool::CreateModelFromFile(
        const std::string& path, const std::span<const MeshLod> lods)
    {
        return CommitModel(PrepareModelFromFile(path, lods));
    }

    std::vector<ModelSubmesh> MeshPool::CreateModelFromFile(
        const std::string& path, const std::initializer_list<MeshLod> lods)
    {
        return CreateModelFromFile(
            path, std::span<const MeshLod>(lods.begin(), lods.size()));
    }

    std::vector<ModelSubmesh> MeshPool::CreateModelFromMemory(
        const std::span<const std::byte> data, const std::string& formatHint,
        const std::span<const MeshLod> lods)
    {
        return CommitModel(PrepareModelFromMemory(data, formatHint, lods));
    }

    std::vector<ModelSubmesh> MeshPool::CreateModelFromMemory(
        const std::span<const std::byte> data, const std::string& formatHint,
        const std::initializer_list<MeshLod> lods)
    {
        return CreateModelFromMemory(
            data, formatHint,
            std::span<const MeshLod>(lods.begin(), lods.size()));
    }

    PreparedModel::PreparedModel()                               = default;
    PreparedModel::~PreparedModel()                              = default;
    PreparedModel::PreparedModel(PreparedModel&& other) noexcept = default;
    PreparedModel& PreparedModel::operator=(PreparedModel&& other) noexcept =
        default;

    bool PreparedModel::IsValid() const
    {
        return mImpl != nullptr;
    }

    std::size_t PreparedModel::SubmeshCount() const
    {
        return mImpl ? mImpl->submeshes.size() : 0;
    }

    SkinnedModel MeshPool::CommitSkinnedModel(PreparedSkinnedModel&& model)
    {
        return CommitSkinnedModel(std::move(model), MaterialImport::Load);
    }

    SkinnedModel MeshPool::CommitSkinnedModel(PreparedSkinnedModel&& model,
                                              MaterialImport         materials)
    {
        if (!model.IsValid())
        {
            if (!model.Error().empty())
                mImpl->logger->LogError("{}", model.Error());
            return {};
        }
        auto result = mImpl->commitSkinnedModel(*model.mImpl, materials);
        model.mImpl.reset();
        return result;
    }

    SkinnedModel MeshPool::CreateSkinnedModelFromFile(
        const std::string& path, const SkinnedImportOptions& options)
    {
        return CommitSkinnedModel(PrepareSkinnedModelFromFile(path, options));
    }

    SkinnedModel MeshPool::CreateSkinnedModelFromFile(
        const std::string& path, const std::span<const MeshLod> lods)
    {
        SkinnedImportOptions options;
        options.lods.assign(lods.begin(), lods.end());
        return CreateSkinnedModelFromFile(path, options);
    }

    SkinnedModel MeshPool::CreateSkinnedModelFromFile(
        const std::string& path, const std::initializer_list<MeshLod> lods)
    {
        return CreateSkinnedModelFromFile(
            path, std::span<const MeshLod>(lods.begin(), lods.size()));
    }

    bool MeshPool::Contains(const MeshHandle mesh) const
    {
        SpinLockGuard guard(mImpl->lock);
        return mImpl->meshes.Contains(mesh);
    }

    Mesh MeshPool::GetMesh(const MeshHandle mesh) const
    {
        SpinLockGuard guard(mImpl->lock);
        return *mImpl->meshes.Find(mesh);
    }

    std::uint32_t MeshPool::GetMeshCount() const
    {
        SpinLockGuard guard(mImpl->lock);
        return mImpl->meshes.Size();
    }

    void MeshPool::BindGeometry(const skr::Arc<CommandPool>& commandPool) const
    {
        mImpl->bindGeometry(commandPool->GetCommandBuffer());
    }

    const skr::Arc<Buffer>& MeshPool::GetVertexBuffer() const
    {
        return mImpl->vertexBuffer;
    }

    const skr::Arc<Buffer>& MeshPool::GetIndexBuffer() const
    {
        return mImpl->indexBuffer;
    }

    void MeshPool::Draw(const skr::Arc<CommandPool>& commandPool,
                        const MeshHandle             mesh)
    {
        if (!mesh.IsValid())
            return;
        mImpl->draw(commandPool, mesh);
    }

    void MeshPool::DrawInstanced(const skr::Arc<CommandPool>& commandPool,
                                 MeshHandle mesh, size_t instanceCount,
                                 size_t firstInstance)
    {
        if (!mesh.IsValid())
            return;
        mImpl->drawInstanced(commandPool, mesh, instanceCount, firstInstance);
    }

    PoolStats MeshPool::GetStats() const
    {
        auto&         i = *mImpl;
        SpinLockGuard guard(i.lock);
        PoolStats     stats { .live     = i.meshes.Size(),
                              .capacity = 0,
                              .gpuBytes = 0 };
        i.meshes.ForEach([&](MeshHandle, const Mesh& mesh) {
            stats.gpuBytes +=
                static_cast<std::uint64_t>(mesh.vertexCount) * sizeof(Vertex);
            for (std::uint32_t lod = 0; lod < mesh.lodCount; ++lod)
            {
                stats.gpuBytes +=
                    static_cast<std::uint64_t>(
                        i.meshLods[mesh.lodBase + lod].indexCount) *
                    sizeof(std::uint32_t);
            }
        });
        return stats;
    }

    void MeshPool::Destroy(const MeshHandle mesh)
    {
        auto& i = *mImpl;
        {
            SpinLockGuard guard(i.lock);
            if (const auto* found = i.meshes.Find(mesh))
                i.releaseImpostor(found->impostor);
            if (!i.meshes.Release(mesh))
                return;
            ++i.revision;
        }
        i.destroyReleasedTextures();
        // Geometry stays in the mega buffers; only the record is recycled.
        const auto queue = i.recycled;
        const auto index = mesh.Index();
        i.device->Retire([queue, index] { queue->Push(index); });
        i.logger->LogTrace("MeshPool::Destroy id={} (geometry retained)",
                           mesh.Index());
    }

    bool MeshPool::SetImpostor(const std::span<const MeshHandle> meshes,
                               const ImpostorAtlas&              atlas,
                               const float                       pixelSize)
    {
        auto& i = *mImpl;
        if (meshes.empty() || atlas.gridSize < 2 || !atlas.albedo ||
            !atlas.normalDepth || !atlas.material || !(atlas.radius > 0.0f) ||
            !(pixelSize > 0.0f))
        {
            i.logger->LogWarning("MeshPool::SetImpostor: invalid arguments");
            return false;
        }

        // Runs after the guard below unlocks.
        struct Flush
        {
            Impl& impl;
            ~Flush() { impl.destroyReleasedTextures(); }
        } flush { i };

        SpinLockGuard guard(i.lock);
        Vec3          lo(std::numeric_limits<float>::max());
        Vec3          hi(std::numeric_limits<float>::lowest());
        for (const auto handle : meshes)
        {
            const auto* mesh = i.meshes.Find(handle);
            if (mesh == nullptr)
            {
                i.logger->LogWarning("MeshPool::SetImpostor: stale mesh");
                return false;
            }
            lo = Min(lo, mesh->aabbMin);
            hi = Max(hi, mesh->aabbMax);
        }

        const float tolerance = atlas.radius * 1e-3f;
        if (Length((lo + hi) * 0.5f - atlas.center) > tolerance ||
            std::abs(Length(hi - lo) * 0.5f - atlas.radius) > tolerance)
        {
            i.logger->LogWarning("MeshPool::SetImpostor: the atlas was not "
                                 "baked from these meshes");
            return false;
        }

        for (const auto handle : meshes)
            i.releaseImpostor(i.meshes.Find(handle)->impostor);

        auto slot = std::ranges::find_if(i.impostors, [](const auto& group) {
            return group.meshes.empty();
        });
        if (slot == i.impostors.end())
        {
            if (i.impostors.size() >= kMaxImpostors)
            {
                i.logger->LogWarning("MeshPool::SetImpostor: table is full");
                return false;
            }
            slot = i.impostors.emplace(i.impostors.end());
        }

        slot->meshes.assign(meshes.begin(), meshes.end());
        slot->info = ImpostorInfo {
            .aabbMin  = Vec4(lo, pixelSize),
            .aabbMax  = Vec4(hi, atlas.frameHalfExtent),
            .sphere   = Vec4(atlas.center, atlas.radius),
            .textures = UVec4(
                TexturePool::BindlessIndex(atlas.albedo),
                TexturePool::BindlessIndex(atlas.normalDepth),
                TexturePool::BindlessIndex(atlas.material), atlas.gridSize),
            .params = UVec4(atlas.mode == ImpostorMode::Hemisphere ? 1u : 0u,
                            0u, 0u, 0u),
        };

        const auto index =
            static_cast<std::uint32_t>(slot - i.impostors.begin()) + 1u;
        for (std::size_t n = 0; n < meshes.size(); ++n)
        {
            auto* mesh          = i.meshes.Find(meshes[n]);
            mesh->impostor      = index;
            mesh->impostorOwner = n == 0;
        }
        ++i.revision;
        return true;
    }

    void MeshPool::ClearImpostor(const MeshHandle mesh)
    {
        auto& i = *mImpl;
        {
            SpinLockGuard guard(i.lock);
            if (const auto* found = i.meshes.Find(mesh))
                i.releaseImpostor(found->impostor);
        }
        i.destroyReleasedTextures();
    }

    void MeshPoolGpuAccess::FillImpostors(const MeshPool&            pool,
                                          std::vector<ImpostorInfo>& out)
    {
        SpinLockGuard guard(pool.mImpl->lock);
        out.clear();
        for (const auto& group : pool.mImpl->impostors)
            out.push_back(group.info);
    }

    std::uint64_t MeshPoolGpuAccess::Revision(const MeshPool& pool)
    {
        return pool.mImpl->revision.load();
    }

    void MeshPoolGpuAccess::BindGeometry(const MeshPool&         pool,
                                         const vk::CommandBuffer commandBuffer)
    {
        pool.mImpl->bindGeometry(commandBuffer);
    }

    void MeshPoolGpuAccess::FillMeshInfos(const MeshPool&        pool,
                                          std::vector<MeshInfo>& out)
    {
        auto&         impl = *pool.mImpl;
        SpinLockGuard guard(impl.lock);

        out.assign(impl.meshes.SlotCount(), MeshInfo {});
        impl.meshes.ForEach([&](MeshHandle handle, const Mesh& mesh) {
            out[handle.Index()] = MeshInfo {
                .lodCount      = mesh.lodCount,
                .lodBase       = mesh.lodBase,
                .impostor      = mesh.impostor,
                .impostorOwner = mesh.impostorOwner ? 1u : 0u,
                .aabbMin       = Vec4(mesh.aabbMin, 0.0f),
                .aabbMax       = Vec4(mesh.aabbMax, 0.0f),
            };
        });
    }

    void MeshPoolGpuAccess::FillMeshLods(const MeshPool&           pool,
                                         std::vector<MeshLodInfo>& out)
    {
        SpinLockGuard guard(pool.mImpl->lock);
        out = pool.mImpl->meshLods;
    }

} // namespace FREYA_NAMESPACE
