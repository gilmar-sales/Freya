#include "Freya/Asset/MeshPool.hpp"

#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/MeshLod.hpp"
#include "Freya/Asset/MeshPoolGpu.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Containers/SlotMap.hpp"
#include "Freya/Containers/SlotRecycleQueue.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/TransferCommandPool.hpp"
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
#include <cmath>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace FREYA_NAMESPACE
{
    constexpr auto MegaBytes           = 1024 * 1024;
    constexpr auto MinVertexBufferSize = 4 * MegaBytes;
    constexpr auto MinIndexBufferSize  = 4 * MegaBytes;

    constexpr unsigned kAssimpCommonFlags =
        aiProcess_CalcTangentSpace | aiProcess_Triangulate |
        aiProcess_SortByPType | aiProcess_GenNormals | aiProcess_GenUVCoords |
        aiProcess_JoinIdenticalVertices | aiProcess_GlobalScale |
        aiProcess_ValidateDataStructure;

    constexpr unsigned kAssimpStaticFlags =
        kAssimpCommonFlags | aiProcess_PreTransformVertices;

    constexpr unsigned kAssimpSkinnedFlags =
        kAssimpCommonFlags | aiProcess_LimitBoneWeights;

    struct PreparedSubmesh
    {
        std::vector<Vertex>                     vertices;
        std::vector<std::vector<std::uint32_t>> lods;
        unsigned                                materialIndex = 0;
    };

    struct PreparedModel::Impl
    {
        Assimp::Importer             importer; // owns `scene`
        const aiScene*               scene = nullptr;
        std::string                  directory; // empty for memory imports
        std::vector<PreparedSubmesh> submeshes;
    };

    struct MeshPool::Impl
    {
        skr::Arc<Device>                device;
        skr::Arc<PhysicalDevice>        physicalDevice;
        skr::Arc<TransferCommandPool>   transferPool;
        skr::Arc<skr::Logger<MeshPool>> logger;
        skr::Arc<MaterialPool>          materialPool;
        skr::Arc<TexturePool>           texturePool;

        std::vector<skr::Arc<Buffer>> stagingBuffers;
        SpinLock                      stagingLock;

        skr::Arc<Buffer> vertexBuffer;
        std::uint32_t    vertexOffset = 0;

        skr::Arc<Buffer> indexBuffer;
        std::uint32_t    indexOffset = 0;

        // Guards `meshes`, `meshLods` and recycled-slot draining.
        SpinLock lock;
        // Slot index is the GPU mesh index (MeshInfo table, draw meshId).
        SlotMap<Mesh, MeshHandle> meshes { "MeshPool: mesh slots", 0 };
        std::vector<MeshLodInfo>  meshLods;
        // Released mesh slots wait until the device retires draws that may
        // still read the old MeshInfo.
        skr::Arc<SlotRecycleQueue> recycled = skr::MakeArc<SlotRecycleQueue>();

        Impl(skr::Arc<Device> inDevice,
             skr::Arc<PhysicalDevice>
                 inPhysicalDevice,
             skr::Arc<TransferCommandPool>
                 inTransferPool,
             skr::Arc<skr::Logger<MeshPool>>
                 inLogger,
             skr::Arc<MaterialPool>
                 inMaterialPool,
             skr::Arc<TexturePool>
                 inTexturePool) :
            device(std::move(inDevice)),
            physicalDevice(std::move(inPhysicalDevice)),
            transferPool(std::move(inTransferPool)),
            logger(std::move(inLogger)),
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
                const auto cmd = transferPool->CreateCommandBuffer();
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
                transferPool->FreeCommandBuffer(cmd);
            }

            buffer = std::move(newBuffer);
        }

        MeshHandle createMesh(const std::vector<Vertex>& vertices,
                              std::span<const std::vector<std::uint32_t>>
                                         lodIndexSetsIn,
                              const bool inflateAabb = false)
        {
            SpinLockGuard stagingGuard { stagingLock };
            std::vector<std::vector<std::uint32_t>> lodIndexSets;
            lodIndexSets.reserve(kMaxLodsPerMesh);
            for (const auto& lod : lodIndexSetsIn)
            {
                if (lod.empty())
                    continue;
                lodIndexSets.push_back(lod);
                if (lodIndexSets.size() >= kMaxLodsPerMesh)
                    break;
            }
            if (lodIndexSets.empty())
                lodIndexSets.emplace_back();

            logger->LogTrace(
                "Creating mesh with {} vertices, {} LOD(s), LOD0 indices={}.",
                vertices.size(), lodIndexSets.size(),
                lodIndexSets.front().size());

            const auto vertexMemorySize =
                static_cast<std::uint32_t>(vertices.size() * sizeof(Vertex));
            std::uint32_t totalIndexBytes = 0;
            for (const auto& lod : lodIndexSets)
            {
                totalIndexBytes += static_cast<std::uint32_t>(
                    lod.size() * sizeof(std::uint32_t));
            }

            growBuffer(vertexBuffer, vertexOffset, vertexMemorySize,
                       BufferUsage::Vertex, MinVertexBufferSize,
                       "MeshPool vertex buffer");
            growBuffer(indexBuffer, indexOffset, totalIndexBytes,
                       BufferUsage::Index, MinIndexBufferSize,
                       "MeshPool index buffer");

            constexpr auto beginInfo = vk::CommandBufferBeginInfo().setFlags(
                vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
            const auto commandBuffer = transferPool->CreateCommandBuffer();
            commandBuffer.begin(beginInfo);

            const auto stagingBuffer =
                queryStagingBuffer(vertexMemorySize + totalIndexBytes);
            stagingBuffer->Copy(vertices.data(), vertexMemorySize);

            std::uint32_t stagingIndexAt = vertexMemorySize;
            for (const auto& lod : lodIndexSets)
            {
                const auto bytes = static_cast<std::uint32_t>(
                    lod.size() * sizeof(std::uint32_t));
                if (bytes > 0)
                {
                    stagingBuffer->Copy(lod.data(), bytes, stagingIndexAt);
                    stagingIndexAt += bytes;
                }
            }

            const auto vertexCopy =
                vk::BufferCopy()
                    .setSrcOffset(0)
                    .setSize(vertexMemorySize)
                    .setDstOffset(vertexOffset);
            if (vertexMemorySize > 0)
            {
                commandBuffer.copyBuffer(
                    stagingBuffer->Get(), vertexBuffer->Get(), 1, &vertexCopy);
            }

            std::uint32_t srcIndexAt = vertexMemorySize;
            std::uint32_t dstIndexAt = indexOffset;
            for (const auto& lod : lodIndexSets)
            {
                const auto bytes = static_cast<std::uint32_t>(
                    lod.size() * sizeof(std::uint32_t));
                if (bytes == 0)
                    continue;
                const auto indexCopy =
                    vk::BufferCopy()
                        .setSrcOffset(srcIndexAt)
                        .setSize(bytes)
                        .setDstOffset(dstIndexAt);
                commandBuffer.copyBuffer(
                    stagingBuffer->Get(), indexBuffer->Get(), 1, &indexCopy);
                srcIndexAt += bytes;
                dstIndexAt += bytes;
            }

            commandBuffer.end();
            const auto submitInfo =
                vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(
                    &commandBuffer);
            device->SubmitAndWait(device->GetTransferQueue(), submitInfo);
            transferPool->FreeCommandBuffer(commandBuffer);

            glm::vec3 aabbMin(std::numeric_limits<float>::max());
            glm::vec3 aabbMax(std::numeric_limits<float>::lowest());
            for (const auto& v : vertices)
            {
                aabbMin = glm::min(aabbMin, v.position);
                aabbMax = glm::max(aabbMax, v.position);
            }
            if (vertices.empty())
            {
                aabbMin = glm::vec3(0.0f);
                aabbMax = glm::vec3(0.0f);
            }
            if (inflateAabb && !vertices.empty())
            {
                const glm::vec3 center = 0.5f * (aabbMin + aabbMax);
                const glm::vec3 extent = 0.5f * (aabbMax - aabbMin);
                const float     radius = glm::length(extent);
                aabbMin                = center - glm::vec3(radius);
                aabbMax                = center + glm::vec3(radius);
            }

            const auto lodBase = static_cast<std::uint32_t>(meshLods.size());
            const auto vertexOffUnits = static_cast<std::int32_t>(
                vertexOffset / static_cast<std::uint32_t>(sizeof(Vertex)));

            std::uint32_t runningIndexOffset = indexOffset;
            MeshLodInfo   lod0Info {};
            for (std::size_t i = 0; i < lodIndexSets.size(); ++i)
            {
                const auto count =
                    static_cast<std::uint32_t>(lodIndexSets[i].size());
                const auto first =
                    runningIndexOffset /
                    static_cast<std::uint32_t>(sizeof(std::uint32_t));
                const MeshLodInfo info {
                    .indexCount   = count,
                    .firstIndex   = first,
                    .vertexOffset = vertexOffUnits,
                };
                meshLods.push_back(info);
                if (i == 0)
                    lod0Info = info;
                runningIndexOffset +=
                    count * static_cast<std::uint32_t>(sizeof(std::uint32_t));
            }

            const auto mesh = Mesh {
                .vertexBufferOffset = vertexOffset,
                .indexBufferOffset  = indexOffset,
                .firstIndex         = lod0Info.firstIndex,
                .vertexOffset       = lod0Info.vertexOffset,
                .indexCount         = lod0Info.indexCount,
                .lodCount    = static_cast<std::uint32_t>(lodIndexSets.size()),
                .lodBase     = lodBase,
                .aabbMin     = aabbMin,
                .aabbMax     = aabbMax,
                .skinned     = inflateAabb,
                .vertexCount = static_cast<std::uint32_t>(vertices.size()),
            };

            const auto handle = [&] {
                SpinLockGuard guard(lock);
                return meshes.Insert(mesh);
            }();
            vertexOffset += vertexMemorySize;
            indexOffset = runningIndexOffset;
            return handle;
        }

        MeshHandle createMesh(const std::vector<Vertex>&        vertices,
                              const std::vector<std::uint32_t>& indicesIn,
                              const MeshLodBuildOptions&        lodOptions,
                              const bool inflateAabb = false)
        {
            const auto lods =
                BuildMeshLodIndexSets(vertices, indicesIn, lodOptions);
            return createMesh(vertices, lods, inflateAabb);
        }

        /// CPU only: vertex and LOD index data for one aiMesh.
        static PreparedSubmesh buildStaticSubmesh(
            const aiMesh* mesh, const MeshLodBuildOptions& lodOptions)
        {
            PreparedSubmesh            out;
            std::vector<std::uint32_t> indices;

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
                    .position = glm::vec3(aVertex.x, aVertex.y, aVertex.z),
                    .color    = glm::vec3(aColor.r, aColor.g, aColor.b),
                    .normal   = glm::vec3(aNormal.x, aNormal.y, aNormal.z),
                    .tangent  = glm::vec3(aTangent.x, aTangent.y, aTangent.z),
                    .texCoord = glm::vec2(aTextCoord.x, aTextCoord.y),
                });
            }

            for (auto i = 0u; i < mesh->mNumFaces; ++i)
            {
                const auto& face = mesh->mFaces[i];
                for (auto j = 0u; j < face.mNumIndices; ++j)
                    indices.push_back(face.mIndices[j]);
            }

            out.lods = BuildMeshLodIndexSets(out.vertices, indices, lodOptions);
            return out;
        }

        std::unique_ptr<PreparedModel::Impl> readStaticFile(
            const std::string& path) const
        {
            auto model = std::make_unique<PreparedModel::Impl>();
            // Without KEEP_HIERARCHY, PreTransformVertices collapses every
            // submesh into one — Blend materials (e.g. lamp bulb) cannot be
            // assigned and disappear into the opaque body draw.
            model->importer.SetPropertyBool(AI_CONFIG_PP_PTV_KEEP_HIERARCHY,
                                            true);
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
            model->importer.SetPropertyBool(AI_CONFIG_PP_PTV_KEEP_HIERARCHY,
                                            true);
            model->scene = model->importer.ReadFileFromMemory(
                data.data(), data.size(), kAssimpStaticFlags,
                formatHint.c_str());
            // Directory stays empty: external texture paths cannot be
            // resolved without a file location.
            return model;
        }

        std::unique_ptr<PreparedModel::Impl> finishPrepare(
            std::unique_ptr<PreparedModel::Impl> model,
            const std::string& label, const MeshLodBuildOptions& lodOptions)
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
                    auto submesh = buildStaticSubmesh(mesh, lodOptions);
                    submesh.materialIndex = materialIndex;
                    model->submeshes.push_back(std::move(submesh));
                });

            logger->LogTrace("Prepared {} submesh(es) from {}",
                             model->submeshes.size(), label);
            return model;
        }

        /// GPU step: materials, textures and mesh LODs for a prepared model.
        std::vector<ModelSubmesh> commitModel(PreparedModel::Impl& model)
        {
            const auto materials =
                importAllMaterials(model.scene, model.directory);
            auto submeshes = std::vector<ModelSubmesh>();
            submeshes.reserve(model.submeshes.size());
            for (const auto& submesh : model.submeshes)
            {
                const auto material = submesh.materialIndex < materials.size()
                                          ? materials[submesh.materialIndex]
                                          : MaterialHandle {};
                const auto meshId = createMesh(submesh.vertices, submesh.lods);
                submeshes.push_back(ModelSubmesh { meshId, material });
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

        static bool tryTexturePath(const aiMaterial* mat,
                                   aiTextureType     type,
                                   aiString&         out)
        {
            return mat->GetTextureCount(type) > 0 &&
                   mat->GetTexture(type, 0, &out) == AI_SUCCESS &&
                   out.length > 0;
        }

        std::optional<TextureHandle> loadAssimpTexture(
            const aiScene*                                  scene,
            const std::string&                              directory,
            const aiString&                                 texPath,
            std::unordered_map<std::string, TextureHandle>& cache)
        {
            std::string key = texPath.C_Str();
            if (key.empty())
                return std::nullopt;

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
                        texturePool->CreateTextureFromEncodedMemory(bytes);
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
                        rgba.data(), w, h, 4);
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
                auto       file = normalizeSlashes(key);
                const bool absolute =
                    file.size() >= 2 && (file[0] == '/' || file[1] == ':');
                if (!absolute)
                    file = directory + "/" + file;
                const auto loaded = texturePool->CreateTextureFromFile(file);
                if (!loaded)
                    return std::nullopt;
                id = *loaded;
            }

            cache.emplace(key, id);
            return id;
        }

        std::optional<TextureHandle> loadFirstTexture(
            const aiMaterial*  mat,
            const aiScene*     scene,
            const std::string& directory,
            std::initializer_list<aiTextureType>
                                                            types,
            std::unordered_map<std::string, TextureHandle>& cache,
            aiString* matchedPath = nullptr)
        {
            aiString path;
            for (auto type : types)
            {
                if (!tryTexturePath(mat, type, path))
                    continue;
                auto id = loadAssimpTexture(scene, directory, path, cache);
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
            const aiMaterial*                               mat,
            const aiScene*                                  scene,
            const std::string&                              directory,
            std::unordered_map<std::string, TextureHandle>& cache)
        {
            MaterialCreateInfo info {};
            info.metalnessFactor = 0.f;

            info.albedo = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE }, cache);
            info.normal = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_NORMALS, aiTextureType_NORMAL_CAMERA,
                  aiTextureType_HEIGHT },
                cache);
            info.emissive = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_EMISSIVE, aiTextureType_EMISSION_COLOR },
                cache);
            info.occlusion = loadFirstTexture(
                mat, scene, directory,
                { aiTextureType_AMBIENT_OCCLUSION, aiTextureType_LIGHTMAP,
                  aiTextureType_AMBIENT },
                cache);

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
                SetFlag(info.flags, MaterialFlags::PackedMR, true);
                info.roughness = packedTex;
            }
            else if (samePacked || (metalTex && !roughTex))
            {
                SetFlag(info.flags, MaterialFlags::PackedMR, true);
                info.roughness = metalTex ? metalTex : roughTex;
            }
            else
            {
                info.roughness = roughTex;
                info.metalness = metalTex;
            }

            if (info.occlusion && info.roughness &&
                *info.occlusion == *info.roughness)
                SetFlag(info.flags, MaterialFlags::PackedMR, true);

            if (!info.albedo)
            {
                info.albedo = loadFirstTexture(
                    mat, scene, directory, { aiTextureType_OPACITY }, cache);
            }

            aiColor4D base(1.f, 1.f, 1.f, 1.f);
            if (mat->Get(AI_MATKEY_BASE_COLOR, base) != AI_SUCCESS)
            {
                aiColor3D diffuse(1.f, 1.f, 1.f);
                if (mat->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse) == AI_SUCCESS)
                    base = aiColor4D(diffuse.r, diffuse.g, diffuse.b, 1.f);
            }
            info.albedoFactor = glm::vec4(base.r, base.g, base.b, base.a);

            float metallic = 0.f;
            if (mat->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS)
                info.metalnessFactor = metallic;

            float roughness = 1.f;
            if (mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS)
                info.roughnessFactor = roughness;

            aiColor3D emissive(1.f, 1.f, 1.f);
            if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
                info.emissiveFactor = { emissive.r, emissive.g, emissive.b };

            float emissiveIntensity = 1.f;
            if (mat->Get(AI_MATKEY_EMISSIVE_INTENSITY, emissiveIntensity) ==
                AI_SUCCESS)
                info.emissiveFactor *= emissiveIntensity;

            float aoStrength = 1.f;
            if (mat->Get(AI_MATKEY_GLTF_TEXTURE_STRENGTH(
                             aiTextureType_AMBIENT_OCCLUSION, 0),
                         aoStrength) == AI_SUCCESS)
                info.aoFactor = aoStrength;

            float opacity = 1.f;
            mat->Get(AI_MATKEY_OPACITY, opacity);
            info.albedoFactor.a *= opacity;

            aiString alphaMode;
            if (mat->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS)
            {
                const std::string mode = alphaMode.C_Str();
                if (mode == "MASK")
                    info.alphaMode = AlphaMode::Mask;
                else if (mode == "BLEND")
                    info.alphaMode = AlphaMode::Blend;
            }
            else if (info.albedoFactor.a < 0.99f)
            {
                info.alphaMode = AlphaMode::Blend;
            }

            float cutoff = 0.5f;
            if (mat->Get(AI_MATKEY_GLTF_ALPHACUTOFF, cutoff) == AI_SUCCESS)
                info.alphaCutoff = cutoff;
            else if (info.alphaMode == AlphaMode::Mask)
                info.alphaCutoff = 0.5f;

            int twoSided = 0;
            if (mat->Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS)
                SetFlag(info.flags, MaterialFlags::DoubleSided, twoSided != 0);

            int shading = 0;
            if (mat->Get(AI_MATKEY_SHADING_MODEL, shading) == AI_SUCCESS)
                SetFlag(info.flags, MaterialFlags::Unlit,
                        shading == aiShadingMode_Unlit);

            float clearcoat = 0.f;
            if (mat->Get(AI_MATKEY_CLEARCOAT_FACTOR, clearcoat) == AI_SUCCESS)
                info.clearcoat = clearcoat;
            float coatRough = 0.03f;
            if (mat->Get(AI_MATKEY_CLEARCOAT_ROUGHNESS_FACTOR, coatRough) ==
                AI_SUCCESS)
                info.clearcoatRoughness = coatRough;

            float transmission = 0.f;
            if (mat->Get(AI_MATKEY_TRANSMISSION_FACTOR, transmission) ==
                AI_SUCCESS)
            {
                info.transmission = transmission;
                if (transmission > 1e-3f && info.alphaMode == AlphaMode::Opaque)
                    info.alphaMode = AlphaMode::Blend;
            }
            float ior = 1.5f;
            if (mat->Get(AI_MATKEY_REFRACTI, ior) == AI_SUCCESS)
                info.ior = ior;

            return materialPool->Create(info);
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

        static glm::mat4 toGlm(const aiMatrix4x4& m)
        {
            // Assimp stores rows contiguously; glm is column-major.
            return glm::transpose(glm::make_mat4(&m.a1));
        }

        static std::string aiName(const aiString& s)
        {
            return std::string(s.C_Str());
        }

        void collectBoneNames(
            const aiScene*                                  scene,
            std::unordered_map<std::string, std::uint32_t>& nameToIndex,
            Skeleton&                                       skeleton)
        {
            for (unsigned m = 0; m < scene->mNumMeshes; ++m)
            {
                const aiMesh* mesh = scene->mMeshes[m];
                for (unsigned b = 0; b < mesh->mNumBones; ++b)
                {
                    const auto name = aiName(mesh->mBones[b]->mName);
                    if (nameToIndex.contains(name))
                        continue;
                    const auto idx =
                        static_cast<std::uint32_t>(skeleton.names.size());
                    nameToIndex.emplace(name, idx);
                    skeleton.names.push_back(name);
                    skeleton.parents.push_back(-1);
                    skeleton.inverseBind.push_back(
                        toGlm(mesh->mBones[b]->mOffsetMatrix));
                    skeleton.restLocal.push_back(glm::mat4(1.f));
                    skeleton.nonBoneParent.push_back(glm::mat4(1.f));
                }
            }
        }

        /// Assimp only lists bones that have vertex weights. Hierarchy /
        /// animation targets without weights (Waist, Origin, rootJoint, …)
        /// must still be joints or their channels are dropped and FK breaks.
        void collectAnimationJoints(
            const aiScene*                                  scene,
            std::unordered_map<std::string, std::uint32_t>& nameToIndex,
            Skeleton&                                       skeleton)
        {
            auto addJoint = [&](const std::string& name) {
                if (name.empty() || nameToIndex.contains(name))
                    return;
                const auto idx =
                    static_cast<std::uint32_t>(skeleton.names.size());
                nameToIndex.emplace(name, idx);
                skeleton.names.push_back(name);
                skeleton.parents.push_back(-1);
                skeleton.inverseBind.push_back(glm::mat4(1.f));
                skeleton.restLocal.push_back(glm::mat4(1.f));
                skeleton.nonBoneParent.push_back(glm::mat4(1.f));
            };

            for (unsigned a = 0; a < scene->mNumAnimations; ++a)
            {
                const aiAnimation* anim = scene->mAnimations[a];
                for (unsigned c = 0; c < anim->mNumChannels; ++c)
                    addJoint(aiName(anim->mChannels[c]->mNodeName));
            }

            // Ensure every joint's scene ancestors are joints too.
            std::function<bool(const aiNode*)> mark =
                [&](const aiNode* node) -> bool {
                bool subtree = false;
                for (unsigned i = 0; i < node->mNumChildren; ++i)
                    subtree = mark(node->mChildren[i]) || subtree;
                const auto name    = aiName(node->mName);
                const bool isJoint = nameToIndex.contains(name);
                if (subtree || isJoint)
                    addJoint(name);
                return subtree || isJoint || nameToIndex.contains(name);
            };
            mark(scene->mRootNode);
        }

        /// Rebuild every IBM as inverse(bind global). Assimp only stores
        /// offsets for weighted bones; after inserting hierarchy/anim joints
        /// the bind globals are the source of truth and rest skin stays I.
        void finalizeHierarchyInverseBinds(Skeleton& skeleton)
        {
            const auto n = skeleton.JointCount();
            if (n == 0)
                return;

            std::vector<glm::mat4>             bindGlobal(n, glm::mat4(1.f));
            std::vector<std::uint8_t>          done(n, 0);
            std::function<void(std::uint32_t)> compute = [&](std::uint32_t i) {
                if (done[i])
                    return;
                const auto parent = skeleton.parents[i];
                if (parent >= 0)
                    compute(static_cast<std::uint32_t>(parent));
                const glm::mat4 bridge =
                    i < skeleton.nonBoneParent.size()
                        ? skeleton.nonBoneParent[i]
                        : glm::mat4(1.f);
                const glm::mat4 local = skeleton.restLocal[i];
                if (parent >= 0)
                    bindGlobal[i] =
                        bindGlobal[static_cast<std::uint32_t>(parent)] *
                        bridge * local;
                else
                    bindGlobal[i] = bridge * local;
                done[i] = 1;
            };
            for (std::uint32_t i = 0; i < n; ++i)
                compute(i);

            for (std::uint32_t i = 0; i < n; ++i)
                skeleton.inverseBind[i] = glm::inverse(bindGlobal[i]);
        }

        void assignParentsAndRest(
            const aiNode*                                   node,
            const std::int32_t                              parentBone,
            const glm::mat4&                                parentAccum,
            std::unordered_map<std::string, std::uint32_t>& nameToIndex,
            Skeleton&                                       skeleton)
        {
            const auto      name  = aiName(node->mName);
            const glm::mat4 local = toGlm(node->mTransformation);
            if (const auto it = nameToIndex.find(name); it != nameToIndex.end())
            {
                const auto self = static_cast<std::int32_t>(it->second);
                skeleton.parents[it->second]       = parentBone;
                skeleton.restLocal[it->second]     = local;
                skeleton.nonBoneParent[it->second] = parentAccum;
                for (unsigned i = 0; i < node->mNumChildren; ++i)
                    assignParentsAndRest(node->mChildren[i], self,
                                         glm::mat4(1.f), nameToIndex, skeleton);
                return;
            }
            const glm::mat4 accum = parentAccum * local;
            for (unsigned i = 0; i < node->mNumChildren; ++i)
                assignParentsAndRest(node->mChildren[i], parentBone, accum,
                                     nameToIndex, skeleton);
        }

        MeshHandle processSkinnedMesh(
            const aiMesh* mesh, const aiScene* scene,
            const std::unordered_map<std::string, std::uint32_t>& nameToIndex,
            const MeshLodBuildOptions&                            lodOptions)
        {
            std::vector<Vertex>        vertices(mesh->mNumVertices);
            std::vector<std::uint32_t> indices;

            for (auto i = 0u; i < mesh->mNumVertices; ++i)
            {
                const auto& aVertex = mesh->mVertices[i];
                const auto& aNormal =
                    mesh->mNormals ? mesh->mNormals[i] : aiVector3D(0, 1, 0);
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

                vertices[i] = Vertex {
                    .position = glm::vec3(aVertex.x, aVertex.y, aVertex.z),
                    .color    = glm::vec3(aColor.r, aColor.g, aColor.b),
                    .normal   = glm::vec3(aNormal.x, aNormal.y, aNormal.z),
                    .tangent  = glm::vec3(aTangent.x, aTangent.y, aTangent.z),
                    .texCoord = glm::vec2(aTextCoord.x, aTextCoord.y),
                    .joints   = glm::uvec4(0),
                    .weights  = glm::vec4(0.f),
                };
            }

            std::vector<std::uint32_t> weightCounts(mesh->mNumVertices, 0);
            for (unsigned b = 0; b < mesh->mNumBones; ++b)
            {
                const aiBone* bone = mesh->mBones[b];
                const auto    it   = nameToIndex.find(aiName(bone->mName));
                if (it == nameToIndex.end())
                    continue;
                const std::uint32_t joint = it->second;
                for (unsigned w = 0; w < bone->mNumWeights; ++w)
                {
                    const auto& aw   = bone->mWeights[w];
                    const auto  vi   = aw.mVertexId;
                    auto&       slot = weightCounts[vi];
                    if (slot >= 4 || aw.mWeight <= 0.f)
                        continue;
                    vertices[vi].joints[slot]  = joint;
                    vertices[vi].weights[slot] = aw.mWeight;
                    ++slot;
                }
            }

            for (auto& v : vertices)
            {
                const float sum =
                    v.weights.x + v.weights.y + v.weights.z + v.weights.w;
                if (sum > 1e-6f)
                    v.weights /= sum;
                else
                    v.weights = glm::vec4(1.f, 0.f, 0.f, 0.f);
            }

            for (auto i = 0u; i < mesh->mNumFaces; ++i)
            {
                const auto& face = mesh->mFaces[i];
                for (auto j = 0u; j < face.mNumIndices; ++j)
                    indices.push_back(face.mIndices[j]);
            }

            return createMesh(vertices, indices, lodOptions,
                              /*inflateAabb=*/true);
        }

        void processSkinnedNode(
            std::vector<ModelSubmesh>& submeshes, const aiNode* node,
            const aiScene*                                        scene,
            const std::unordered_map<std::string, std::uint32_t>& nameToIndex,
            const std::vector<MaterialHandle>&                    materials,
            const MeshLodBuildOptions&                            lodOptions)
        {
            for (unsigned int i = 0; i < node->mNumMeshes; ++i)
            {
                const aiMesh* mesh = scene->mMeshes[node->mMeshes[i]];
                const auto    meshId =
                    processSkinnedMesh(mesh, scene, nameToIndex, lodOptions);
                const auto matIndex = mesh->mMaterialIndex;
                const auto material =
                    matIndex < materials.size() ? materials[matIndex]
                                                : MaterialHandle {};
                submeshes.push_back(ModelSubmesh { meshId, material });
            }
            for (unsigned int i = 0; i < node->mNumChildren; ++i)
                processSkinnedNode(submeshes, node->mChildren[i], scene,
                                   nameToIndex, materials, lodOptions);
        }

        static AnimationClip convertAnimation(
            const aiAnimation*                                    anim,
            const std::unordered_map<std::string, std::uint32_t>& nameToIndex)
        {
            AnimationClip clip;
            clip.name       = aiName(anim->mName);
            const float tps = anim->mTicksPerSecond > 0.0
                                  ? static_cast<float>(anim->mTicksPerSecond)
                                  : 25.f;
            clip.ticksPerSecond = tps;
            clip.duration =
                static_cast<float>(anim->mDuration) / std::max(tps, 1e-6f);

            for (unsigned c = 0; c < anim->mNumChannels; ++c)
            {
                const aiNodeAnim* ch = anim->mChannels[c];
                const auto        it = nameToIndex.find(aiName(ch->mNodeName));
                if (it == nameToIndex.end())
                    continue;

                AnimationChannel out;
                out.jointIndex = it->second;
                out.translations.reserve(ch->mNumPositionKeys);
                for (unsigned i = 0; i < ch->mNumPositionKeys; ++i)
                {
                    const auto& k = ch->mPositionKeys[i];
                    out.translations.push_back(AnimationVecKey {
                        .time  = static_cast<float>(k.mTime) / tps,
                        .value = glm::vec3(k.mValue.x, k.mValue.y, k.mValue.z),
                    });
                }
                out.rotations.reserve(ch->mNumRotationKeys);
                for (unsigned i = 0; i < ch->mNumRotationKeys; ++i)
                {
                    const auto& k = ch->mRotationKeys[i];
                    out.rotations.push_back(AnimationQuatKey {
                        .time  = static_cast<float>(k.mTime) / tps,
                        .value = glm::normalize(glm::quat(
                            k.mValue.w, k.mValue.x, k.mValue.y, k.mValue.z)),
                    });
                }
                out.scales.reserve(ch->mNumScalingKeys);
                for (unsigned i = 0; i < ch->mNumScalingKeys; ++i)
                {
                    const auto& k = ch->mScalingKeys[i];
                    out.scales.push_back(AnimationVecKey {
                        .time  = static_cast<float>(k.mTime) / tps,
                        .value = glm::vec3(k.mValue.x, k.mValue.y, k.mValue.z),
                    });
                }
                clip.channels.push_back(std::move(out));
            }
            return clip;
        }

        SkinnedModel createSkinnedModelFromFile(
            const std::string& path, const MeshLodBuildOptions& lodOptions)
        {
            SkinnedModel out;
            logger->LogTrace("Creating skinned model from file: {}", path);
            Assimp::Importer importer;
            importer.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, 4);
            const aiScene* scene = importer.ReadFile(path, kAssimpSkinnedFlags);

            if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE ||
                !scene->mRootNode)
            {
                logger->LogError("Failed loading skinned mesh: {}",
                                 importer.GetErrorString());
                return out;
            }

            std::unordered_map<std::string, std::uint32_t> nameToIndex;
            collectBoneNames(scene, nameToIndex, out.skeleton);
            collectAnimationJoints(scene, nameToIndex, out.skeleton);
            if (out.skeleton.JointCount() == 0)
            {
                logger->LogError("Skinned load found no bones in '{}'; use "
                                 "CreateModelFromFile for static models.",
                                 path);
                return out;
            }

            assignParentsAndRest(scene->mRootNode, -1, glm::mat4(1.f),
                                 nameToIndex, out.skeleton);
            finalizeHierarchyInverseBinds(out.skeleton);

            const auto directory = normalizeSlashes(parentDirectory(path));
            const auto materials = importAllMaterials(scene, directory);
            processSkinnedNode(out.submeshes, scene->mRootNode, scene,
                               nameToIndex, materials, lodOptions);

            for (unsigned a = 0; a < scene->mNumAnimations; ++a)
                out.clips.push_back(
                    convertAnimation(scene->mAnimations[a], nameToIndex));

            logger->LogTrace(
                "Loaded skinned model '{}' ({} submeshes, {} joints, {} clips)",
                path, out.submeshes.size(), out.skeleton.JointCount(),
                out.clips.size());
            return out;
        }

        void bindGeometry(const skr::Arc<CommandPool>& commandPool) const
        {
            constexpr vk::DeviceSize zeroOffset = 0;
            auto&                    cb = commandPool->GetCommandBuffer();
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
            bindGeometry(commandPool);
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
            bindGeometry(commandPool);
            commandPool->GetCommandBuffer().drawIndexed(
                mesh.indexCount, instanceCount, mesh.firstIndex,
                mesh.vertexOffset, firstInstance);
        }
    };

    MeshPool::MeshPool(const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mImpl(std::make_unique<Impl>(
            serviceProvider->GetService<Device>(),
            serviceProvider->GetService<PhysicalDevice>(),
            serviceProvider->GetService<TransferCommandPool>(),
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
            catch (...)
            {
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

    MeshHandle MeshPool::CreateMesh(const std::vector<Vertex>& vertices,
                                    std::span<const std::vector<std::uint32_t>>
                                        lodIndexSets)
    {
        return MeshHandle { mImpl->createMesh(vertices, lodIndexSets) };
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

    SkinnedModel MeshPool::CreateSkinnedModelFromFile(
        const std::string& path, const MeshLodBuildOptions& lodOptions)
    {
        return mImpl->createSkinnedModelFromFile(path, lodOptions);
    }

    bool MeshPool::Contains(const MeshHandle mesh) const
    {
        SpinLockGuard guard(mImpl->lock);
        return mImpl->meshes.Contains(mesh);
    }

    const Mesh& MeshPool::GetMesh(const MeshHandle mesh) const
    {
        SpinLockGuard guard(mImpl->lock);
        // Reference valid until the next mesh creation or destruction.
        return *mImpl->meshes.Find(mesh);
    }

    std::uint32_t MeshPool::GetMeshCount() const
    {
        SpinLockGuard guard(mImpl->lock);
        return mImpl->meshes.Size();
    }

    void MeshPool::BindGeometry(const skr::Arc<CommandPool>& commandPool) const
    {
        mImpl->bindGeometry(commandPool);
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
            if (!i.meshes.Release(mesh))
                return;
        }
        // Geometry stays in the mega buffers; only the record is recycled.
        const auto queue = i.recycled;
        const auto index = mesh.Index();
        i.device->Retire([queue, index] { queue->Push(index); });
        i.logger->LogTrace("MeshPool::Destroy id={} (geometry retained)",
                           mesh.Index());
    }

    void MeshPoolGpuAccess::FillMeshInfos(const MeshPool&        pool,
                                          std::vector<MeshInfo>& out)
    {
        auto&         impl = *pool.mImpl;
        SpinLockGuard guard(impl.lock);

        out.assign(impl.meshes.SlotCount(), MeshInfo {});
        impl.meshes.ForEach([&](MeshHandle handle, const Mesh& mesh) {
            out[handle.Index()] = MeshInfo {
                .lodCount = mesh.lodCount,
                .lodBase  = mesh.lodBase,
                .aabbMin  = glm::vec4(mesh.aabbMin, 0.0f),
                .aabbMax  = glm::vec4(mesh.aabbMax, 0.0f),
            };
        });
    }

    void MeshPoolGpuAccess::FillMeshLods(const MeshPool&           pool,
                                         std::vector<MeshLodInfo>& out)
    {
        out = pool.mImpl->meshLods;
    }

} // namespace FREYA_NAMESPACE
