#include <Freya/Core/Gpu/StaticCullBlocks.hpp>
#include <Freya/Math/Geometry.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <random>
#include <set>
#include <vector>

namespace
{
    constexpr std::uint32_t kCount = 4000;

    struct Field
    {
        std::vector<fra::SceneInstance>  instances;
        std::vector<fra::SceneTransform> transforms;
        std::vector<fra::Aabb>           meshes;

        Field()
        {
            meshes.push_back({ fra::Vec3(-0.5f), fra::Vec3(0.5f) });

            std::mt19937                          random(7);
            std::uniform_real_distribution<float> spread(-200.0f, 200.0f);
            for (std::uint32_t i = 0; i < kCount; ++i)
            {
                fra::SceneTransform transform;
                transform.position = { spread(random), 0.0f, spread(random) };
                instances.push_back({ .meshId = 0, .entityId = i });
                transforms.push_back(transform);
            }
        }

        std::set<std::uint32_t> Cull(const fra::Mat4& viewProj) const
        {
            fra::StaticCullBlocks blocks;
            blocks.Build(instances, transforms, meshes);
            std::vector<std::uint32_t> ids(blocks.InstanceCount());
            std::uint32_t              visibleBlocks = 0;
            const auto n = blocks.Cull(viewProj, ids.data(), visibleBlocks);
            EXPECT_LE(visibleBlocks, blocks.BlockCount());
            return { ids.begin(), ids.begin() + n };
        }
    };

    fra::Mat4 View(const fra::Vec3& target)
    {
        return fra::Perspective(1.0f, 1.0f, 0.1f, 80.0f) *
               fra::LookAt(fra::Vec3(0.0f, 2.0f, 0.0f), target,
                           fra::Vec3(0.0f, 1.0f, 0.0f));
    }
} // namespace

TEST(StaticCullBlocks, KeepsEveryInstanceInViewAndDropsMostOthers)
{
    const Field field;
    for (const auto& target :
         { fra::Vec3(0.0f, 0.0f, -10.0f), fra::Vec3(10.0f, 0.0f, 3.0f) })
    {
        const auto viewProj = View(target);
        const auto frustum  = fra::Frustum::FromViewProjection(viewProj);
        const auto kept     = field.Cull(viewProj);

        for (std::uint32_t i = 0; i < kCount; ++i)
        {
            const fra::Aabb box = fra::Aabb::FromCenterExtents(
                field.transforms[i].position, fra::Vec3(0.5f));
            if (fra::Overlaps(frustum, box))
                EXPECT_TRUE(kept.contains(i)) << "instance " << i;
        }
        EXPECT_LT(kept.size(), kCount / 2);
    }
}

TEST(StaticCullBlocks, SkipsHiddenSlotsAndKeepsUnknownMeshes)
{
    Field field;
    field.instances[1].flags     = fra::SceneInstanceFlags::Hidden;
    field.instances[2].meshId    = 99;
    field.transforms[2].position = { 0.0f, 0.0f, 500.0f }; // behind

    const auto kept = field.Cull(View(fra::Vec3(0.0f, 0.0f, -10.0f)));
    EXPECT_FALSE(kept.contains(1));
    EXPECT_TRUE(kept.contains(2));
}
