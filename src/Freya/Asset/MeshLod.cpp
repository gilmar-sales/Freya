#include "Freya/Asset/MeshLod.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>
#include <utility>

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

    MeshLod MeshLod::Simplify(const MeshLodSimplify& settings)
    {
        return MeshLod { .source = settings };
    }

    MeshLod MeshLod::Geometry(std::vector<Vertex>        vertices,
                              std::vector<std::uint32_t> indices)
    {
        return MeshLod { .source = MeshLodGeometry {
                             std::move(vertices), std::move(indices) } };
    }

    MeshLod MeshLod::File(std::string path)
    {
        return MeshLod { .source = MeshLodFile { std::move(path) } };
    }

    MeshLod MeshLod::Impostor(ImpostorBaker&             baker,
                              const ImpostorBakeOptions& options,
                              const MaterialHandle       material)
    {
        return MeshLod { .source = MeshLodImpostor { .baker    = &baker,
                                                     .options  = options,
                                                     .material = material } };
    }

    MeshLod MeshLod::Impostor(const ImpostorAtlas& atlas)
    {
        return MeshLod { .source = MeshLodImpostor { .atlas = atlas } };
    }

    MeshLod MeshLod::Below(const float pixels) const
    {
        auto level       = *this;
        level.screenSize = pixels;
        return level;
    }

    std::expected<MeshLodSet, std::string> BuildMeshLodSet(
        const std::span<const Vertex>        vertices,
        const std::span<const std::uint32_t> indices,
        const std::span<const MeshLod>       chain,
        const std::span<const std::uint8_t>  vertexLock)
    {
        float       previousSize = std::numeric_limits<float>::max();
        std::size_t meshLevels   = 0;
        for (std::size_t i = 0; i < chain.size(); ++i)
        {
            const float size = chain[i].screenSize;
            if (!std::isfinite(size) || size < 0.0f)
                return std::unexpected("invalid screen size");
            if (size > 0.0f)
            {
                if (size >= previousSize)
                    return std::unexpected(
                        "screen sizes must decrease from level to level");
                previousSize = size;
            }
            if (!std::holds_alternative<MeshLodImpostor>(chain[i].source))
                ++meshLevels;
            else if (i + 1 != chain.size())
                return std::unexpected("the impostor must be the last level");
        }
        if (meshLevels > kMaxLodsPerMesh - 1)
            return std::unexpected("too many mesh levels");

        MeshLodSet set;
        set.vertices.assign(vertices.begin(), vertices.end());
        set.lods.emplace_back(indices.begin(), indices.end());
        set.screenSizes.push_back(0.0f);

        for (std::size_t i = 0; i < chain.size(); ++i)
        {
            const auto& level = chain[i];
            const auto  name  = "LOD" + std::to_string(i + 1);

            if (const auto* simplify =
                    std::get_if<MeshLodSimplify>(&level.source))
            {
                if (!(simplify->ratio > 0.0f && simplify->ratio < 1.0f))
                    return std::unexpected(name + ": ratio must be in (0, 1)");

                const MeshLodBuildOptions options {
                    .ratios           = { simplify->ratio, 0.0f, 0.0f },
                    .targetError      = simplify->targetError,
                    .minSourceIndices = 0,
                    .uvWeight         = simplify->uvWeight,
                    .normalWeight     = simplify->normalWeight,
                    .permissive       = simplify->permissive,
                    .prune            = simplify->prune,
                    .regularize       = simplify->regularize,
                    .lockBorder       = simplify->lockBorder,
                };
                auto built = BuildMeshLodIndexSets(
                    vertices, indices, options, vertexLock);
                if (built.size() < 2 ||
                    static_cast<double>(built[1].size()) >
                        static_cast<double>(set.lods.back().size()) *
                            kMaxLevelSize)
                {
                    set.warnings.push_back(
                        name + " dropped: it does not reduce the previous "
                               "level enough");
                    continue;
                }
                set.lods.push_back(std::move(built[1]));
            }
            else if (const auto* geometry =
                         std::get_if<MeshLodGeometry>(&level.source))
            {
                const auto count = geometry->vertices.size();
                if (geometry->indices.empty() ||
                    geometry->indices.size() % 3 != 0 ||
                    std::ranges::any_of(geometry->indices, [count](auto index) {
                        return index >= count;
                    }))
                    return std::unexpected(name + ": invalid geometry");

                const auto base =
                    static_cast<std::uint32_t>(set.vertices.size());
                set.vertices.insert(set.vertices.end(),
                                    geometry->vertices.begin(),
                                    geometry->vertices.end());
                auto& lod = set.lods.emplace_back(geometry->indices);
                for (auto& index : lod)
                    index += base;
            }
            else if (std::holds_alternative<MeshLodFile>(level.source))
            {
                return std::unexpected(
                    name + ": File levels need a model import");
            }
            else
            {
                continue;
            }
            set.screenSizes.push_back(level.screenSize);
        }

        return set;
    }

} // namespace FREYA_NAMESPACE
