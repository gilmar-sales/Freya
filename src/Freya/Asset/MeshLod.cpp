#include "Freya/Asset/MeshLod.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <unordered_map>

#include <meshoptimizer.h>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::size_t kAttrFloats = 5; // uv.xy + normal.xyz

        /// A level must be at most this fraction of the previous one.
        constexpr double kMaxLevelSize = 0.85;

        using PositionKey = std::array<std::uint32_t, 3>;

        PositionKey positionKey(const Vec3& p)
        {
            // + 0.0f folds -0 into +0.
            return { std::bit_cast<std::uint32_t>(p.x + 0.0f),
                     std::bit_cast<std::uint32_t>(p.y + 0.0f),
                     std::bit_cast<std::uint32_t>(p.z + 0.0f) };
        }

        struct PositionHash
        {
            std::size_t operator()(const PositionKey& k) const
            {
                return (static_cast<std::size_t>(k[0]) * 73856093u) ^
                       (static_cast<std::size_t>(k[1]) * 19349663u) ^
                       (static_cast<std::size_t>(k[2]) * 83492791u);
            }
        };

        void packAttributes(std::span<const Vertex> vertices,
                            std::vector<float>&     outAttrs)
        {
            outAttrs.resize(vertices.size() * kAttrFloats);
            for (std::size_t i = 0; i < vertices.size(); ++i)
            {
                const auto& v = vertices[i];
                float*      a = outAttrs.data() + i * kAttrFloats;
                a[0]          = v.texCoord.x;
                a[1]          = v.texCoord.y;
                a[2]          = v.normal.x;
                a[3]          = v.normal.y;
                a[4]          = v.normal.z;
            }
        }
    } // namespace

    std::vector<std::vector<std::uint32_t>> BuildMeshLodIndexSets(
        std::span<const Vertex>        vertices,
        std::span<const std::uint32_t> indices,
        const MeshLodBuildOptions&     options,
        std::span<const std::uint8_t>  vertexLock)
    {
        std::vector<std::vector<std::uint32_t>> lods;
        lods.reserve(kMaxLodsPerMesh);
        lods.emplace_back(indices.begin(), indices.end());

        if (!options.enabled || vertices.empty() || indices.size() < 3 ||
            indices.size() < options.minSourceIndices)
            return lods;

        std::vector<float> positions(vertices.size() * 3);
        for (std::size_t i = 0; i < vertices.size(); ++i)
        {
            positions[i * 3 + 0] = vertices[i].position.x;
            positions[i * 3 + 1] = vertices[i].position.y;
            positions[i * 3 + 2] = vertices[i].position.z;
        }

        std::vector<float> attrs;
        packAttributes(vertices, attrs);

        const float attrWeights[kAttrFloats] = {
            options.uvWeight,     options.uvWeight,     options.normalWeight,
            options.normalWeight, options.normalWeight,
        };

        const bool locked =
            vertexLock.size() == vertices.size() &&
            std::ranges::any_of(vertexLock, [](auto v) { return v != 0; });
        std::vector<unsigned char> locks;
        if (locked)
        {
            locks.resize(vertices.size());
            for (std::size_t i = 0; i < locks.size(); ++i)
                locks[i] = vertexLock[i] ? meshopt_SimplifyVertex_Lock : 0;
        }

        unsigned int simplifyFlags = 0;
        if (options.permissive)
            simplifyFlags |= meshopt_SimplifyPermissive;
        // Pruning drops whole pieces, borders included.
        if (options.prune && !locked && !options.lockBorder)
            simplifyFlags |= meshopt_SimplifyPrune;
        if (options.regularize)
            simplifyFlags |= meshopt_SimplifyRegularizeLight;

        if (options.lockBorder)
            simplifyFlags |= meshopt_SimplifyLockBorder;

        const auto& lod0 = lods[0];

        for (std::size_t level = 0;
             level < options.ratios.size() && lods.size() < kMaxLodsPerMesh;
             ++level)
        {
            const float ratio = options.ratios[level];
            if (!(ratio > 0.0f && ratio < 1.0f))
                continue;

            auto targetCount = static_cast<std::size_t>(std::floor(
                static_cast<double>(lod0.size()) * static_cast<double>(ratio)));
            targetCount      = (targetCount / 3u) * 3u;
            if (targetCount < 3 || targetCount >= lod0.size())
                continue;
            if (!lods.empty() && targetCount >= lods.back().size())
                continue;

            std::vector<std::uint32_t> simplified(lod0.size());
            float                      resultError = 0.0f;
            const std::size_t          written = meshopt_simplifyWithAttributes(
                simplified.data(), lod0.data(), lod0.size(), positions.data(),
                vertices.size(), sizeof(float) * 3, attrs.data(),
                sizeof(float) * kAttrFloats, attrWeights, kAttrFloats,
                locked ? locks.data() : nullptr, targetCount,
                options.targetError, simplifyFlags, &resultError);

            if (written < 3)
                break;
            // Not worth a level; a later, smaller target may still be.
            if (static_cast<double>(written) >
                static_cast<double>(lods.back().size()) * kMaxLevelSize)
                continue;

            simplified.resize(written);
            meshopt_optimizeVertexCache(simplified.data(), simplified.data(),
                                        simplified.size(), vertices.size());

            lods.push_back(std::move(simplified));
        }

        return lods;
    }

    std::vector<std::vector<std::uint8_t>> BuildSharedVertexLocks(
        std::span<const std::span<const Vertex>> parts)
    {
        // Position -> first part using it, or kShared.
        constexpr std::size_t kShared = static_cast<std::size_t>(-1);
        std::unordered_map<PositionKey, std::size_t, PositionHash> owners;
        for (std::size_t p = 0; p < parts.size(); ++p)
        {
            for (const auto& v : parts[p])
            {
                const auto [it, added] =
                    owners.try_emplace(positionKey(v.position), p);
                if (!added && it->second != p)
                    it->second = kShared;
            }
        }

        std::vector<std::vector<std::uint8_t>> locks(parts.size());
        for (std::size_t p = 0; p < parts.size(); ++p)
        {
            for (std::size_t i = 0; i < parts[p].size(); ++i)
            {
                if (owners.at(positionKey(parts[p][i].position)) != kShared)
                    continue;
                locks[p].resize(parts[p].size(), 0);
                locks[p][i] = 1;
            }
        }
        return locks;
    }

} // namespace FREYA_NAMESPACE
