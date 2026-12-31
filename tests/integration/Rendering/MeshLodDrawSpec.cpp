#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace
{
    struct LodCheck
    {
        /// entityId -> indices of the draw
        std::map<std::uint32_t, std::uint32_t> draws;
        std::vector<std::uint32_t>             impostors;
        std::uint32_t                          fileLods             = 0;
        bool                                   badChainRejected     = false;
        std::uint32_t                          texturesWithImpostor = 0;
        std::uint32_t                          texturesAfterDestroy = 0;
        std::vector<std::uint32_t>             skinnedLods;
        std::string                            error;
    };

    LodCheck gLod;

    /// Axis-aligned box, counter-clockwise from outside.
    void Box(const fra::Vec3 lo, const fra::Vec3 hi,
             std::vector<fra::Vertex>&   vertices,
             std::vector<std::uint32_t>& indices)
    {
        const fra::Vec3 normals[] = {
            { 1, 0, 0 },  { -1, 0, 0 }, { 0, 1, 0 },
            { 0, -1, 0 }, { 0, 0, 1 },  { 0, 0, -1 }
        };
        for (const auto& n : normals)
        {
            const fra::Vec3 up =
                n.y != 0.0f ? fra::Vec3 { 0, 0, 1 } : fra::Vec3 { 0, 1, 0 };
            const fra::Vec3 right = fra::Cross(up, n);
            const auto      base  = static_cast<std::uint32_t>(vertices.size());
            for (const auto& c : { fra::Vec2 { -1, -1 }, fra::Vec2 { 1, -1 },
                                   fra::Vec2 { 1, 1 }, fra::Vec2 { -1, 1 } })
            {
                const auto  unit = n + right * c.x + up * c.y;
                fra::Vertex v {};
                v.position = { unit.x > 0 ? hi.x : lo.x,
                               unit.y > 0 ? hi.y : lo.y,
                               unit.z > 0 ? hi.z : lo.z };
                v.color    = { 1, 1, 1 };
                v.normal   = n;
                v.tangent  = right;
                vertices.push_back(v);
            }
            for (const std::uint32_t i : { 0u, 1u, 2u, 0u, 2u, 3u })
                indices.push_back(base + i);
        }
    }

    /// OBJ with `triangles` coplanar triangles covering a unit square.
    std::string WriteObj(const std::string& name, const int triangles)
    {
        const auto    path = std::filesystem::temp_directory_path() / name;
        std::ofstream file(path);
        file << "v -0.5 -0.5 0\nv 0.5 -0.5 0\nv 0.5 0.5 0\nv -0.5 0.5 0\n"
                "vn 0 0 1\nvt 0 0\nf 1/1/1 2/1/1 3/1/1\n";
        if (triangles > 1)
            file << "f 1/1/1 3/1/1 4/1/1\n";
        return path.string();
    }

    class MeshLodDrawApp final : public fra::AbstractApplication
    {
      public:
        explicit MeshLodDrawApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            try
            {
                const auto services = GetRootServiceProvider();
                mMeshes             = services->GetService<fra::MeshPool>();
                mTextures           = services->GetService<fra::TexturePool>();
                const auto material =
                    services->GetService<fra::MaterialBuilder>()->Build();

                std::vector<fra::Vertex>   vertices;
                std::vector<std::uint32_t> indices;
                Box({ -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f }, vertices,
                    indices);
                const auto quad = [&] {
                    return fra::MeshLod::Geometry(
                        { vertices.begin(), vertices.begin() + 4 },
                        { 0, 1, 2, 0, 2, 3 });
                };

                // Entities 1-2: explicit size. 3-4: the default ladder.
                const auto sized = mMeshes->CreateMesh(
                    vertices, indices, { quad().Below(20.0f) });
                const auto plain =
                    mMeshes->CreateMesh(vertices, indices, { quad() });
                gLod.badChainRejected =
                    !mMeshes
                         ->CreateMesh(
                             vertices, indices,
                             { fra::MeshLod::Simplify({ .ratio = 2.0f }) })
                         .IsValid();

                // Entities 5-6: levels from files.
                const auto base  = WriteObj("freya_lod0.obj", 2);
                const auto low   = WriteObj("freya_lod1.obj", 1);
                const auto model = mMeshes->CreateModelFromFile(
                    base, { fra::MeshLod::File(low).Below(20.0f) });
                if (model.size() != 1)
                    throw std::runtime_error("model import failed");
                gLod.fileLods = mMeshes->GetMesh(model[0].mesh).lodCount;

                const std::string rig = FREYA_SKINNED_FIXTURE_ROOT "/rig.gltf";
                for (const auto& part :
                     mMeshes
                         ->CreateSkinnedModelFromFile(
                             rig, { fra::MeshLod::File(rig).Below(20.0f) })
                         .submeshes)
                    gLod.skinnedLods.push_back(
                        mMeshes->GetMesh(part.mesh).lodCount);

                // Entities 7-8: a baked impostor as the last level.
                fra::ImpostorBaker baker(GetMainServiceProvider());
                mImpostorMesh = mMeshes->CreateMesh(
                    vertices, indices,
                    { fra::MeshLod::Impostor(baker, {}, material)
                          .Below(20.0f) });
                gLod.texturesWithImpostor = mTextures->GetStats().live;

                std::uint32_t entity = 1;
                // Side by side, so none occludes another: near ones above
                // the axis, far ones below it.
                float column = -1.2f;
                for (const auto mesh :
                     { sized, plain, model[0].mesh, mImpostorMesh })
                {
                    for (const auto position :
                         { fra::Vec3 { column, 0.8f, 0.0f },
                           fra::Vec3 { column * 100.0f, -80.0f, -594.0f } })
                    {
                        fra::Scene::Instance instance {};
                        instance.mesh      = mesh;
                        instance.material  = material;
                        instance.transform = fra::SceneTransform::FromMatrix(
                            fra::Translate(fra::Mat4(1.0f), position));
                        instance.entityId = entity++;
                        mScene.Add(instance);
                    }
                    column += 0.8f;
                }
            }
            catch (const std::exception& e)
            {
                gLod.error = e.what();
            }
        }

        void Update() override
        {
            if (!gLod.error.empty() || mFrame > 8)
            {
                if (mWindow)
                    mWindow->Close();
                return;
            }
            if (mFrame == 8)
            {
                const auto indirect =
                    GetMainServiceProvider()
                        ->GetService<fra::IndirectDrawSystem>();
                std::uint32_t                  count = 0;
                std::vector<fra::CullSurvivor> survivors;
                indirect->ReadbackCullOutputsAggregated(0, count, survivors);
                for (const auto& s : survivors)
                    gLod.draws[s.entityId] = s.indexCount;
                indirect->ReadbackImpostorSurvivors(0, gLod.impostors);
                mMeshes->Destroy(mImpostorMesh);
                gLod.texturesAfterDestroy = mTextures->GetStats().live;
                ++mFrame;
                return;
            }
            ++mFrame;

            mRenderer->UpdateCamera(
                fra::Vec3(0.0f, 0.0f, 6.0f), fra::Vec3(0.0f, 0.0f, 0.0f),
                fra::Vec3(0.0f, 1.0f, 0.0f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        skr::Arc<fra::MeshPool>    mMeshes;
        skr::Arc<fra::TexturePool> mTextures;
        fra::MeshHandle            mImpostorMesh {};
        fra::Scene                 mScene;
        int                        mFrame = 0;
    };
} // namespace

TEST(MeshLodDraw, ChainsSelectTheirLevelsByScreenSize)
{
    const auto app =
        skr::ApplicationBuilder()
            .WithExtension<fra::FreyaExtension>([](fra::FreyaExtension freya) {
                freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                    o.SetShaderRoot(FREYA_SHADER_ROOT);
                    o.SetTextureAnisotropy(4.0f);
                    FreyaGpuTests::ApplyTestUpscaler(o);
                    o.SetTitle("MeshLodDraw")
                        .SetWidth(256)
                        .SetHeight(256)
                        .SetVSync(false)
                        .SetFullscreen(false)
                        .SetTextureMipBias(-0.5f)
                        // Every default level applies at any window size.
                        .SetMeshLodPixelRef(100000.0f)
                        .SetDrawDistance(2000.0f);
                });
            })
            .Build<MeshLodDrawApp>();
    app->Run();

    ASSERT_TRUE(gLod.error.empty()) << gLod.error;
    EXPECT_TRUE(gLod.badChainRejected);
    EXPECT_EQ(gLod.fileLods, 2u);
    EXPECT_EQ(gLod.skinnedLods, (std::vector<std::uint32_t>(4, 2u)));
    // Near: LOD0 for the 20 px level, already LOD1 for the huge default.
    EXPECT_EQ(gLod.draws[1], 36u);
    EXPECT_EQ(gLod.draws[2], 6u);
    EXPECT_EQ(gLod.draws[3], 6u);
    EXPECT_EQ(gLod.draws[4], 6u);
    EXPECT_EQ(gLod.draws[5], 6u);
    EXPECT_EQ(gLod.draws[6], 3u);
    EXPECT_EQ(gLod.draws[7], 36u);
    EXPECT_EQ(gLod.draws.count(8), 0u);
    EXPECT_EQ(gLod.impostors, std::vector<std::uint32_t> { 7u });
    EXPECT_EQ(gLod.texturesAfterDestroy + 3u, gLod.texturesWithImpostor);
}
