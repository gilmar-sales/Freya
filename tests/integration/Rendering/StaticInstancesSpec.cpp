#ifndef FREYA_SHADER_ROOT
    #define FREYA_SHADER_ROOT "./Resources/Shaders"
#endif

#include "../Support/GpuTestUpscaler.hpp"
#include <Freya/Math/Math.hpp>

#include <vulkan/vulkan.hpp>

#include <Freya/Advanced.hpp>
#include <Freya/Asset/SceneInstanceUpload.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <memory>
#include <string>
#include <vector>

namespace
{
    // The culls run with an identity view-projection: positions are NDC, so
    // x in [-1, 1] is on screen and x = 5 is off it. Depth z = 0.5 is inside.
    constexpr float kBoxHalf = 0.05f;
    constexpr float kOffX    = 5.0f;

    struct Expect
    {
        std::vector<std::uint32_t> single; ///< entity ids drawn single-sided
        std::vector<std::uint32_t> dbl;    ///< entity ids drawn double-sided
        /// Visible single-sided instances, on screen or not.
        std::uint32_t singleCount = 0;
    };

    struct ScenarioState
    {
        std::vector<std::string> errors;
        bool                     finished = false;
    };

    ScenarioState gScenario;

    fra::MeshHandle CreateBox(fra::MeshPool& pool, const float half)
    {
        const fra::Vec3 corners[8] = {
            { -half, -half, -half }, { half, -half, -half },
            { -half, half, -half },  { half, half, -half },
            { -half, -half, half },  { half, -half, half },
            { -half, half, half },   { half, half, half },
        };
        std::vector<fra::Vertex> verts(8);
        for (int i = 0; i < 8; ++i)
        {
            verts[i].position = corners[i];
            verts[i].normal   = { 0.f, 1.f, 0.f };
            verts[i].color    = { 1.f, 1.f, 1.f };
            verts[i].tangent  = { 1.f, 0.f, 0.f };
            verts[i].texCoord = { 0.f, 0.f };
        }
        const std::vector<std::uint32_t> indices = {
            0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7, 0, 2, 4, 2, 6, 4,
            1, 5, 3, 3, 5, 7, 2, 3, 6, 3, 7, 6, 0, 4, 1, 1, 4, 5,
        };
        return pool.CreateMesh(verts, indices);
    }

    fra::SceneInstanceUpload Box(const fra::MeshHandle     mesh,
                                 const fra::MaterialHandle material,
                                 const std::uint32_t entityId, const float x)
    {
        fra::SceneInstanceUpload u {};
        u.transform.position = fra::Vec3(x, 0.0f, 0.5f);
        u.mesh               = mesh;
        u.material           = material;
        u.entityId           = entityId;
        return u;
    }

    std::vector<std::uint32_t> Sorted(std::vector<std::uint32_t> ids)
    {
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    /// Records one camera cull on frame slot `frame` and reads the survivors.
    bool CullFrame(fra::IndirectDrawSystem& indirect,
                   fra::CommandPool& commandPool, fra::Device& device,
                   const std::uint32_t frame, std::uint32_t& outCount,
                   std::vector<fra::CullSurvivor>& outSurvivors)
    {
        commandPool.SetCommandBufferIndex(frame);
        auto& cb = commandPool.GetCommandBuffer();
        cb.reset();
        cb.begin(vk::CommandBufferBeginInfo().setFlags(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

        indirect.SetCullView(fra::Vec3(0.0f), vk::Extent2D { 64, 64 });
        indirect.DispatchCull(fra::Mat4(1.0f), fra::CullMode::Camera);

        cb.end();
        const auto submit =
            vk::SubmitInfo().setCommandBufferCount(1).setPCommandBuffers(&cb);
        device.GetGraphicsQueue().submit(submit);
        device.GetGraphicsQueue().waitIdle();

        return indirect.ReadbackCullOutputs(
            frame, fra::kTechniqueFilterAll, outCount, outSurvivors);
    }

    /// Survivors must be exactly the expected ids. Single-sided ones must
    /// land in the single range [0, singleCount), double-sided after it.
    void CheckSurvivors(const std::string& label, const std::uint32_t frame,
                        const std::uint32_t                   drawCount,
                        const std::vector<fra::CullSurvivor>& survivors,
                        const Expect&                         expect)
    {
        std::vector<std::uint32_t> got;
        got.reserve(survivors.size());
        for (const auto& s : survivors)
            got.push_back(s.entityId);

        std::vector<std::uint32_t> want = expect.single;
        want.insert(want.end(), expect.dbl.begin(), expect.dbl.end());

        const auto where = label + " frame " + std::to_string(frame);
        if (Sorted(got) != Sorted(want))
        {
            std::string msg = where + ": survivors";
            for (const auto id : got)
                msg += " " + std::to_string(id);
            msg += " (expected";
            for (const auto id : want)
                msg += " " + std::to_string(id);
            gScenario.errors.push_back(msg + ")");
            return;
        }
        if (drawCount != survivors.size())
            gScenario.errors.push_back(where + ": drawCount mismatch");

        for (const auto& s : survivors)
        {
            const bool single =
                std::find(expect.single.begin(), expect.single.end(),
                          s.entityId) != expect.single.end();
            const bool inSingleRange = s.slot < expect.singleCount;
            if (single != inSingleRange)
            {
                gScenario.errors.push_back(
                    where + ": entityId " + std::to_string(s.entityId) +
                    " at slot " + std::to_string(s.slot) +
                    " is on the wrong side of singleCount " +
                    std::to_string(expect.singleCount));
            }
        }
    }

    class StaticInstancesApp final : public fra::AbstractApplication
    {
      public:
        explicit StaticInstancesApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            try
            {
                RunScenario();
            }
            catch (const std::exception& ex)
            {
                gScenario.errors.push_back(
                    std::string("exception: ") + ex.what());
            }
            gScenario.finished = true;
            mDone              = true;
        }

        void Update() override
        {
            if (mDone && mWindow)
                mWindow->Close();
        }

      private:
        void RunScenario()
        {
            auto sp = GetMainServiceProvider();
            auto meshPool =
                GetRootServiceProvider()->GetService<fra::MeshPool>();
            auto materialPool =
                GetRootServiceProvider()->GetService<fra::MaterialPool>();
            auto indirect    = sp->GetService<fra::IndirectDrawSystem>();
            auto commandPool = sp->GetService<fra::CommandPool>();
            auto device      = sp->GetService<fra::Device>();
            if (!meshPool || !materialPool || !indirect || !commandPool ||
                !device)
            {
                gScenario.errors.push_back("missing Freya services");
                return;
            }

            const auto mesh = CreateBox(*meshPool, kBoxHalf);
            const auto single =
                fra::MaterialBuilder(materialPool)
                    .SetAlbedoFactor({ 1.f, 1.f, 1.f, 1.f })
                    .SetFlags(fra::MaterialFlags::ReceiveShadow)
                    .Build();
            const auto dbl =
                fra::MaterialBuilder(materialPool)
                    .SetAlbedoFactor({ 1.f, 1.f, 1.f, 1.f })
                    .SetFlags(fra::MaterialFlags::DoubleSided |
                              fra::MaterialFlags::ReceiveShadow)
                    .Build();

            // Dynamic upload of this step: empty or the two boxes below.
            const std::vector<fra::SceneInstanceUpload> dynamic = {
                Box(mesh, single, 20, 0.5f),
                Box(mesh, dbl, 21, -0.8f),
            };
            const std::vector<fra::SceneInstanceUpload> none;

            // One step: upload (or commit only), then check both slots.
            auto runStep =
                [&](const std::string&                           label,
                    const std::vector<fra::SceneInstanceUpload>& upload,
                    const bool commitOnly, const Expect& expect) {
                    for (std::uint32_t frame = 0; frame < 2; ++frame)
                    {
                        if (commitOnly)
                        {
                            indirect->CommitSceneFrame(frame);
                        }
                        else
                        {
                            indirect->BeginSceneInstances();
                            indirect->ReserveSceneInstances(
                                static_cast<std::uint32_t>(upload.size()));
                            indirect->UploadSceneInstances(upload);
                            indirect->EndSceneInstances(frame);
                        }

                        std::uint32_t                  count = 0;
                        std::vector<fra::CullSurvivor> survivors;
                        if (!CullFrame(*indirect, *commandPool, *device, frame,
                                       count, survivors))
                        {
                            gScenario.errors.push_back(
                                label + ": readback failed");
                            return;
                        }
                        CheckSurvivors(label, frame, count, survivors, expect);
                    }
                };

            // Step 1: only static instances (e12 is off screen).
            std::vector<fra::SceneInstanceUpload> batch = {
                Box(mesh, single, 10, -0.5f),
                Box(mesh, dbl, 11, 0.0f),
                Box(mesh, single, 12, kOffX),
            };
            const auto handle = indirect->CreateStaticInstances(batch);
            if (!handle.IsValid())
            {
                gScenario.errors.push_back("CreateStaticInstances failed");
                return;
            }
            runStep("static only", none, false,
                    { .single = { 10 }, .dbl = { 11 }, .singleCount = 2 });

            // Step 2: static and dynamic together.
            runStep(
                "static + dynamic", dynamic, false,
                { .single = { 10, 20 }, .dbl = { 11, 21 }, .singleCount = 3 });

            // Step 3 and 4: hide the batch, then show it again.
            if (!indirect->SetStaticInstancesVisible(handle, false))
                gScenario.errors.push_back("hide failed");
            runStep("hidden batch", dynamic, false,
                    { .single = { 20 }, .dbl = { 21 }, .singleCount = 1 });
            if (!indirect->SetStaticInstancesVisible(handle, true))
                gScenario.errors.push_back("show failed");
            runStep(
                "shown again", dynamic, false,
                { .single = { 10, 20 }, .dbl = { 11, 21 }, .singleCount = 3 });

            // Step 5: an update bigger than the region (1000 more instances
            // off screen) moves the per-frame upload to a new base.
            batch.clear();
            batch.push_back(Box(mesh, single, 10, -0.5f));
            batch.push_back(Box(mesh, dbl, 11, 0.0f));
            batch.push_back(Box(mesh, single, 12, kOffX));
            for (std::uint32_t i = 0; i < 1000; ++i)
                batch.push_back(Box(mesh, single, 1000 + i, kOffX));
            if (!indirect->UpdateStaticInstances(handle, batch))
                gScenario.errors.push_back("big update failed");
            runStep("update bigger than capacity", dynamic, false,
                    { .single      = { 10, 20 },
                      .dbl         = { 11, 21 },
                      .singleCount = 1003 });

            // Step 6: the batch changes, the frame only commits. The dynamic
            // upload from the previous step must survive.
            batch[0] = Box(mesh, single, 10, kOffX);
            batch[2] = Box(mesh, single, 12, -0.5f);
            if (!indirect->UpdateStaticInstances(handle, batch))
                gScenario.errors.push_back("move update failed");
            runStep("commit without dynamic change", none, true,
                    { .single      = { 12, 20 },
                      .dbl         = { 11, 21 },
                      .singleCount = 1003 });

            // Step 7: destroy the batch; the stale handle must be refused.
            if (!indirect->DestroyStaticInstances(handle))
                gScenario.errors.push_back("destroy failed");
            if (indirect->UpdateStaticInstances(handle, batch) ||
                indirect->SetStaticInstancesVisible(handle, false) ||
                indirect->DestroyStaticInstances(handle))
            {
                gScenario.errors.push_back("stale handle was accepted");
            }
            runStep("destroyed", dynamic, false,
                    { .single = { 20 }, .dbl = { 21 }, .singleCount = 1 });

            checkCpuCulling();

            // Step 8: a new batch in the same renderer.
            const std::vector<fra::SceneInstanceUpload> second = {
                Box(mesh, single, 30, -0.3f),
                Box(mesh, dbl, 31, 0.3f),
            };
            if (!indirect->CreateStaticInstances(second).IsValid())
                gScenario.errors.push_back("second create failed");
            runStep(
                "second batch", dynamic, false,
                { .single = { 20, 30 }, .dbl = { 21, 31 }, .singleCount = 2 });
        }

        /// A field wider than the view, in scattered upload order: CPU
        /// culling must send less to the GPU and keep the same survivors.
        void checkCpuCulling()
        {
            auto sp = GetMainServiceProvider();
            auto meshPool =
                GetRootServiceProvider()->GetService<fra::MeshPool>();
            auto materialPool =
                GetRootServiceProvider()->GetService<fra::MaterialPool>();
            auto indirect    = sp->GetService<fra::IndirectDrawSystem>();
            auto commandPool = sp->GetService<fra::CommandPool>();
            auto device      = sp->GetService<fra::Device>();

            const auto mesh     = CreateBox(*meshPool, kBoxHalf);
            const auto material = fra::MaterialBuilder(materialPool)
                                      .SetAlbedoFactor({ 1.f, 1.f, 1.f, 1.f })
                                      .Build();

            constexpr std::uint32_t               kCount = 8000;
            std::vector<fra::SceneInstanceUpload> field;
            for (std::uint32_t i = 0; i < kCount; ++i)
            {
                // 6151 is coprime with kCount: every column, out of order.
                const auto column = (i * 6151u) % kCount;
                field.push_back(
                    Box(mesh, material, 5000 + i, -40.0f + 0.01f * column));
            }
            const auto handle = indirect->CreateStaticInstances(field);

            std::array<std::vector<std::uint32_t>, 2> seen;
            for (const bool cpu : { false, true })
            {
                indirect->SetCpuCulling(cpu);
                indirect->BeginSceneInstances();
                indirect->EndSceneInstances(0);
                std::uint32_t                  count = 0;
                std::vector<fra::CullSurvivor> survivors;
                if (!CullFrame(*indirect, *commandPool, *device, 0, count,
                               survivors))
                {
                    gScenario.errors.push_back("cpu cull: readback failed");
                    return;
                }
                for (const auto& s : survivors)
                    seen[cpu].push_back(s.entityId);
                std::ranges::sort(seen[cpu]);
            }

            if (seen[0].empty() || seen[0] != seen[1])
            {
                gScenario.errors.push_back(
                    "cpu cull: " + std::to_string(seen[0].size()) +
                    " survivors without it, " + std::to_string(seen[1].size()) +
                    " with it");
            }
            const auto stats = indirect->GetCpuCullStats();
            if (stats.staticInstances < kCount ||
                stats.visibleInstances >= stats.staticInstances / 2)
            {
                gScenario.errors.push_back(
                    "cpu cull: kept " + std::to_string(stats.visibleInstances) +
                    " of " + std::to_string(stats.staticInstances));
            }
            indirect->DestroyStaticInstances(handle);
        }

        bool mDone = false;
    };

    void RunStaticInstancesScenario()
    {
        gScenario = {};
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [](fra::FreyaExtension freya) {
                            freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                                o.SetShaderRoot(FREYA_SHADER_ROOT);
                                FreyaGpuTests::ApplyTestUpscaler(o);
                                o.SetTitle("FreyaGpuTests static instances")
                                    .SetWidth(64)
                                    .SetHeight(64)
                                    .SetVSync(false)
                                    .SetFullscreen(false)
                                    .WithReverseZ(true);
                            });
                        })
                    .Build<StaticInstancesApp>();
            app->Run();
        }
        catch (const std::exception& ex)
        {
            gScenario.errors.push_back(
                std::string("Vulkan/Freya init: ") + ex.what());
        }
    }
} // namespace

TEST(StaticInstances, SurvivorsFollowBatchAndDynamicChanges)
{
    RunStaticInstancesScenario();
    for (const auto& error : gScenario.errors)
        ADD_FAILURE() << error;
    EXPECT_TRUE(gScenario.finished);
}

namespace
{
    constexpr std::uint32_t kImageSize = 128;
    /// Frames for a capture to settle (as TerrainSpec).
    constexpr unsigned kSettleFrames = 12;
    constexpr unsigned kMaxFrames    = 200;

    struct ImageState
    {
        std::string          error;
        fra::ViewportCapture dynamicImage;
        fra::ViewportCapture staticImage;
    };

    ImageState* gImage = nullptr;

    /// Four colours on a grid, seen from above and in front.
    class ImageBatchApp final : public fra::AbstractApplication
    {
      public:
        explicit ImageBatchApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            auto meshPool =
                GetRootServiceProvider()->GetService<fra::MeshPool>();
            auto materialPool =
                GetRootServiceProvider()->GetService<fra::MaterialPool>();
            if (!meshPool || !materialPool)
            {
                gImage->error = "missing Freya services";
                return;
            }

            const auto      mesh      = CreateBox(*meshPool, 0.35f);
            const fra::Vec4 colours[] = {
                { 0.9f, 0.1f, 0.1f, 1.f },
                { 0.1f, 0.9f, 0.1f, 1.f },
                { 0.1f, 0.2f, 0.9f, 1.f },
                { 0.9f, 0.8f, 0.1f, 1.f },
            };
            fra::MaterialHandle materials[4];
            for (std::size_t c = 0; c < 4; ++c)
            {
                materials[c] =
                    fra::MaterialBuilder(materialPool)
                        .SetAlbedoFactor(colours[c])
                        .SetRoughnessFactor(0.6f)
                        .SetMetalnessFactor(0.f)
                        .Build();
            }

            std::uint32_t entity = 1;
            for (int z = -1; z <= 1; ++z)
            {
                for (int x = -2; x <= 1; ++x)
                {
                    fra::SceneInstanceUpload u {};
                    u.transform.position =
                        fra::Vec3(x * 0.9f + 0.45f, 0.0f, z * 0.9f);
                    u.mesh     = mesh;
                    u.material = materials[entity % 4];
                    u.entityId = entity++;
                    mUploads.push_back(u);
                }
            }

            if (!fra::Advanced(*mRenderer)
                     .SetViewportTarget(kImageSize, kImageSize))
                gImage->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto                 advanced = fra::Advanced(*mRenderer);
            fra::ViewportCapture image;
            const bool got = advanced.TryConsumeViewportCapture(image);
            ++mFrames;
            if (got && mFrames > mPhaseStart + kSettleFrames)
            {
                if (mPhase == 0)
                {
                    gImage->dynamicImage = std::move(image);
                    mPhase               = 1;
                    mPhaseStart          = mFrames;
                    mStatic = mRenderer->CreateStaticInstances(mUploads);
                    if (!mStatic.IsValid())
                        gImage->error = "CreateStaticInstances failed";
                }
                else
                {
                    gImage->staticImage = std::move(image);
                }
            }
            if (!gImage->error.empty() || !gImage->staticImage.rgba.empty() ||
                mFrames > kMaxFrames)
            {
                mWindow->Close();
                return;
            }
            (void) advanced.RequestViewportCapture();

            mRenderer->UpdateCamera(fra::Vec3(0.0f, 4.0f, 5.0f),
                                    fra::Vec3(0.0f), fra::Vec3(0, 1, 0));
            mRenderer->BeginFrame();
            mRenderer->BeginSceneInstances();
            if (mPhase == 0)
            {
                mRenderer->ReserveSceneInstances(
                    static_cast<std::uint32_t>(mUploads.size()));
                mRenderer->UploadSceneInstances(mUploads);
            }
            mRenderer->EndSceneInstances();
            mRenderer->EndFrame([] {});
        }

      private:
        std::vector<fra::SceneInstanceUpload> mUploads;
        fra::StaticInstancesHandle            mStatic;
        unsigned                              mFrames     = 0;
        unsigned                              mPhase      = 0;
        unsigned                              mPhaseStart = 0;
    };
} // namespace

TEST(StaticInstances, RendersLikeTheSameDynamicUpload)
{
    ImageState state;
    gImage = &state;
    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::EngineOptionsBuilder& options) {
                                options.SetShaderRoot(FREYA_SHADER_ROOT);
                                options.SetTitle("Freya static batch")
                                    .SetWidth(256)
                                    .SetHeight(256)
                                    .SetVSync(false)
                                    .SetFullscreen(false)
                                    .SetIblIntensity(0.0f)
                                    .SetAmbient(fra::Vec3(1.0f), 1.0f);
                            });
                    })
                .Build<ImageBatchApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gImage = nullptr;

    ASSERT_TRUE(state.error.empty()) << state.error;
    ASSERT_FALSE(state.dynamicImage.rgba.empty());
    ASSERT_FALSE(state.staticImage.rgba.empty());
    ASSERT_EQ(state.dynamicImage.width, state.staticImage.width);
    ASSERT_EQ(state.dynamicImage.height, state.staticImage.height);
    ASSERT_EQ(state.dynamicImage.rgba.size(), state.staticImage.rgba.size());

    // The boxes must be on screen, or the comparison proves nothing.
    std::size_t coloured = 0;
    for (std::size_t i = 0; i < state.dynamicImage.rgba.size(); i += 4)
    {
        const auto* p = &state.dynamicImage.rgba[i];
        if (std::abs(int(p[0]) - int(p[1])) > 60 ||
            std::abs(int(p[1]) - int(p[2])) > 60)
            ++coloured;
    }
    EXPECT_GT(coloured, 500u);

    int         worst     = 0;
    std::size_t differing = 0;
    for (std::size_t i = 0; i < state.dynamicImage.rgba.size(); ++i)
    {
        const int d = std::abs(
            int(state.dynamicImage.rgba[i]) - int(state.staticImage.rgba[i]));
        worst = std::max(worst, d);
        differing += d > 0 ? 1u : 0u;
    }
    EXPECT_LE(worst, 2) << differing << " channels differ";
}
