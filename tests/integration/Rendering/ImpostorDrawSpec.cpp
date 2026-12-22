#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    struct DrawCheck
    {
        bool                       registered       = false;
        bool                       mismatchRejected = false;
        std::vector<std::uint32_t> withImpostor;
        std::vector<std::uint32_t> cleared;
        std::string                error;
    };

    DrawCheck gDraw;

    /// Axis-aligned box, counter-clockwise from outside.
    fra::MeshHandle Box(fra::MeshPool& pool, const fra::Vec3 lo,
                        const fra::Vec3 hi)
    {
        const fra::Vec3 normals[] = {
            { 1, 0, 0 },  { -1, 0, 0 }, { 0, 1, 0 },
            { 0, -1, 0 }, { 0, 0, 1 },  { 0, 0, -1 }
        };
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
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
        return pool.CreateMesh(vertices, indices);
    }

    class ImpostorDrawApp final : public fra::AbstractApplication
    {
      public:
        explicit ImpostorDrawApp(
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
                const auto material =
                    services->GetService<fra::MaterialBuilder>()->Build();

                // Two boxes forming one object.
                mParts = { Box(*mMeshes, { 0, 0, 0 }, { 2, 0.5f, 0.5f }),
                           Box(*mMeshes, { 0, 0, 0 }, { 0.5f, 1.5f, 0.5f }) };
                const std::vector<fra::ImpostorBakePart> parts {
                    { .mesh = mParts[0], .material = material },
                    { .mesh = mParts[1], .material = material },
                };

                fra::ImpostorBaker baker(GetMainServiceProvider());
                const auto         baked = baker.Bake(parts);
                if (!baked)
                    throw std::runtime_error("bake failed");
                gDraw.mismatchRejected = !mMeshes->SetImpostor(
                    std::span(mParts.data(), 1), baked->atlas);
                gDraw.registered = mMeshes->SetImpostor(mParts, baked->atlas);

                // Instances 0-1 near the camera, 2-3 far from it.
                std::uint32_t entity = 1;
                for (const float z : { 0.0f, -150.0f })
                {
                    for (const auto part : mParts)
                    {
                        fra::Scene::Instance instance {};
                        instance.mesh      = part;
                        instance.material  = material;
                        instance.transform = fra::SceneTransform::FromMatrix(
                            fra::Translate(fra::Mat4(1.0f), { 0, 0, z }));
                        instance.entityId = entity++;
                        mScene.Add(instance);
                    }
                }
            }
            catch (const std::exception& e)
            {
                gDraw.error = e.what();
            }
        }

        void Update() override
        {
            if (!gDraw.error.empty() || mFrame > 16)
            {
                if (mWindow)
                    mWindow->Close();
                return;
            }
            if (mFrame == 8 || mFrame == 16)
            {
                const auto indirect =
                    GetMainServiceProvider()
                        ->GetService<fra::IndirectDrawSystem>();
                indirect->ReadbackImpostorSurvivors(
                    0, mFrame == 8 ? gDraw.withImpostor : gDraw.cleared);
                mMeshes->ClearImpostor(mParts[1]);
            }
            ++mFrame;

            mRenderer->UpdateCamera(
                fra::Vec3(0.0f, 1.0f, 6.0f), fra::Vec3(0.0f, 0.0f, 0.0f),
                fra::Vec3(0.0f, 1.0f, 0.0f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        skr::Arc<fra::MeshPool>      mMeshes;
        std::vector<fra::MeshHandle> mParts;
        fra::Scene                   mScene;
        int                          mFrame = 0;
    };
} // namespace

TEST(ImpostorDraw, SmallObjectsBecomeOneImpostorEach)
{
    const auto app =
        skr::ApplicationBuilder()
            .WithExtension<fra::FreyaExtension>([](fra::FreyaExtension freya) {
                freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                    o.SetShaderRoot(FREYA_SHADER_ROOT);
                    FreyaGpuTests::ApplyTestUpscaler(o);
                    o.SetTitle("ImpostorDraw")
                        .SetWidth(256)
                        .SetHeight(256)
                        .SetVSync(false)
                        .SetFullscreen(false);
                });
            })
            .Build<ImpostorDrawApp>();
    app->Run();

    ASSERT_TRUE(gDraw.error.empty()) << gDraw.error;
    EXPECT_TRUE(gDraw.mismatchRejected);
    ASSERT_TRUE(gDraw.registered);
    // Only the far object, drawn once by its first part (instance 2).
    EXPECT_EQ(gDraw.withImpostor, std::vector<std::uint32_t> { 2u });
    EXPECT_TRUE(gDraw.cleared.empty());
}
