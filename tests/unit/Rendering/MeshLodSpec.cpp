#include <Freya/Asset/MeshLod.hpp>
#include <Freya/Asset/Vertex.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <span>
#include <vector>

namespace
{
    fra::Vertex V(float x, float y, float z, float u, float v)
    {
        return fra::Vertex {
            .position = { x, y, z },
            .color    = { 1.f, 1.f, 1.f },
            .normal   = { 0.f, 1.f, 0.f },
            .tangent  = { 1.f, 0.f, 0.f },
            .texCoord = { u, v },
        };
    }

    /// Grid of quads in the XZ plane (enough indices to pass minSourceIndices).
    void MakeGrid(std::vector<fra::Vertex>&   verts,
                  std::vector<std::uint32_t>& indices, int n)
    {
        verts.clear();
        indices.clear();
        verts.reserve(static_cast<std::size_t>((n + 1) * (n + 1)));
        for (int z = 0; z <= n; ++z)
        {
            for (int x = 0; x <= n; ++x)
            {
                const float u = static_cast<float>(x) / static_cast<float>(n);
                const float v = static_cast<float>(z) / static_cast<float>(n);
                verts.push_back(
                    V(static_cast<float>(x), 0.f, static_cast<float>(z), u, v));
            }
        }
        for (int z = 0; z < n; ++z)
        {
            for (int x = 0; x < n; ++x)
            {
                const auto i0 = static_cast<std::uint32_t>(z * (n + 1) + x);
                const auto i1 = i0 + 1;
                const auto i2 = i0 + static_cast<std::uint32_t>(n + 1);
                const auto i3 = i2 + 1;
                indices.push_back(i0);
                indices.push_back(i2);
                indices.push_back(i1);
                indices.push_back(i1);
                indices.push_back(i2);
                indices.push_back(i3);
            }
        }
    }
} // namespace

TEST(MeshLod, KeepsLod0AndDisablesCleanly)
{
    std::vector<fra::Vertex>   verts;
    std::vector<std::uint32_t> indices;
    MakeGrid(verts, indices, 16);

    fra::MeshLodBuildOptions off { .enabled = false };
    const auto only = fra::BuildMeshLodIndexSets(verts, indices, off);
    EXPECT_EQ(only.size(), 1u);
    EXPECT_EQ(only[0].size(), indices.size());

    fra::MeshLodBuildOptions tiny { .minSourceIndices = 1'000'000 };
    const auto skipped = fra::BuildMeshLodIndexSets(verts, indices, tiny);
    EXPECT_EQ(skipped.size(), 1u);
}

TEST(MeshLod, DecimatesWithSharedVertices)
{
    std::vector<fra::Vertex>   verts;
    std::vector<std::uint32_t> indices;
    MakeGrid(verts, indices, 32);
    EXPECT_GE(indices.size(), 768u);

    const auto lods = fra::BuildMeshLodIndexSets(verts, indices, {});
    EXPECT_GE(lods.size(), 2u);
    EXPECT_LE(lods.size(), fra::kMaxLodsPerMesh);
    EXPECT_EQ(lods[0].size(), indices.size());

    for (std::size_t i = 1; i < lods.size(); ++i)
    {
        EXPECT_EQ(lods[i].size() % 3, 0u);
        EXPECT_LT(lods[i].size(), lods[i - 1].size());
        for (const auto idx : lods[i])
            EXPECT_LT(idx, verts.size());
    }
}

TEST(MeshLod, PermissiveCollapsesAcrossAttributeSeams)
{
    std::vector<fra::Vertex>   grid;
    std::vector<std::uint32_t> gridIndices;
    MakeGrid(grid, gridIndices, 32);

    // Unshare every triangle and give each its own UV island.
    std::vector<fra::Vertex>   verts;
    std::vector<std::uint32_t> indices;
    for (std::size_t i = 0; i < gridIndices.size(); ++i)
    {
        auto vertex = grid[gridIndices[i]];
        vertex.texCoord.x += 1e-3f * static_cast<float>((i / 3) % 7);
        indices.push_back(static_cast<std::uint32_t>(verts.size()));
        verts.push_back(vertex);
    }

    const auto seamBound = fra::BuildMeshLodIndexSets(
        verts, indices,
        { .permissive = false, .prune = false, .regularize = false });
    const auto permissive = fra::BuildMeshLodIndexSets(verts, indices, {});

    ASSERT_GE(permissive.size(), 2u);
    const auto coarsest = [](const auto& lods) { return lods.back().size(); };
    EXPECT_LT(coarsest(permissive), coarsest(seamBound));
}

TEST(MeshLod, DropsLevelsThatBarelyReduce)
{
    std::vector<fra::Vertex>   verts;
    std::vector<std::uint32_t> indices;
    MakeGrid(verts, indices, 32);

    const auto lods = fra::BuildMeshLodIndexSets(
        verts, indices, { .ratios = { 0.5f, 0.49f, 0.48f } });

    for (std::size_t i = 1; i < lods.size(); ++i)
        EXPECT_LE(lods[i].size() * 100, lods[i - 1].size() * 85);
}

TEST(MeshLod, SharedVerticesStayInEveryLod)
{
    std::vector<fra::Vertex>   verts;
    std::vector<std::uint32_t> indices;
    MakeGrid(verts, indices, 32);

    // Two halves of the grid as separate meshes, split at x = 16.
    std::vector<fra::Vertex>   part[2];
    std::vector<std::uint32_t> partIndices[2];
    for (std::size_t i = 0; i < indices.size(); i += 3)
    {
        const float maxX = std::max(
            { verts[indices[i]].position.x, verts[indices[i + 1]].position.x,
              verts[indices[i + 2]].position.x });
        const int side = maxX <= 16.f ? 0 : 1;
        for (std::size_t k = 0; k < 3; ++k)
        {
            partIndices[side].push_back(
                static_cast<std::uint32_t>(part[side].size()));
            part[side].push_back(verts[indices[i + k]]);
        }
    }

    const std::span<const fra::Vertex> parts[] = { part[0], part[1] };
    const auto locks = fra::BuildSharedVertexLocks(parts);
    ASSERT_EQ(locks.size(), 2u);

    for (int side = 0; side < 2; ++side)
    {
        const auto lods = fra::BuildMeshLodIndexSets(
            part[side], partIndices[side], {}, locks[side]);
        ASSERT_GE(lods.size(), 2u);
        for (const auto& lod : lods)
        {
            std::set<float> borderZ;
            for (const auto index : lod)
                if (part[side][index].position.x == 16.f)
                    borderZ.insert(part[side][index].position.z);
            EXPECT_EQ(borderZ.size(), 33u);
        }
    }
}

TEST(MeshLod, UnrelatedPartsAreNotLocked)
{
    const std::vector<fra::Vertex> a { V(0, 0, 0, 0, 0), V(0, 0, 0, 1, 1) };
    const std::vector<fra::Vertex> b { V(5, 0, 0, 0, 0) };

    const std::span<const fra::Vertex> parts[] = { a, b };
    for (const auto& lock : fra::BuildSharedVertexLocks(parts))
        EXPECT_TRUE(lock.empty());
}
