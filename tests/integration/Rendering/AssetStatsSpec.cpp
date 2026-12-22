#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    struct StatsResult
    {
        bool        ran               = false;
        bool        textureCounted    = false;
        bool        rgbaBytesCounted  = false;
        bool        bc7ExactBytes     = false;
        bool        bc7Supported      = false;
        bool        stagingReported   = false;
        bool        budgetReported    = false;
        bool        meshCounted       = false;
        bool        materialCounted   = false;
        bool        builderCounted    = false;
        bool        pressureEdgeOnce  = false;
        bool        statsReturnToBase = false;
        bool        meshSlotReused    = false;
        std::string error;
    };

    StatsResult gResult;

    class AssetStatsApp final : public fra::AbstractApplication
    {
      public:
        explicit AssetStatsApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            try
            {
                gResult.ran = true;
                auto textures =
                    GetRootServiceProvider()->GetService<fra::TexturePool>();
                auto meshes =
                    GetRootServiceProvider()->GetService<fra::MeshPool>();
                auto materials =
                    GetRootServiceProvider()->GetService<fra::MaterialPool>();

                const auto texBase  = textures->GetStats();
                const auto meshBase = meshes->GetStats();
                const auto matBase  = materials->GetStats();

                // RGBA8 8x8 from memory: at least the base level is counted.
                const std::vector<std::uint8_t> pixels(8 * 8 * 4, 0x80);
                const auto                      rgba =
                    textures->CreateTextureFromMemory(pixels.data(), 8, 8, 4);
                const auto afterRgba   = textures->GetStats();
                gResult.textureCounted = afterRgba.live == texBase.live + 1;
                gResult.rgbaBytesCounted =
                    afterRgba.gpuBytes >= texBase.gpuBytes + 8 * 8 * 4;

                // BC7 8x8 with 2 levels: 4 blocks + 1 block = 80 bytes.
                gResult.bc7Supported =
                    textures->SupportsFormat(fra::TextureFormat::Bc7Unorm);
                const auto beforeBc = textures->GetStats().gpuBytes;
                const auto bc       = textures->CreateTexture(
                    fra::TextureFormat::Bc7Unorm, 8, 8, 2);
                const auto afterBc = textures->GetStats().gpuBytes;
                gResult.bc7ExactBytes =
                    !gResult.bc7Supported || (bc && afterBc - beforeBc == 80);
                if (bc)
                    textures->Destroy(*bc);

                gResult.stagingReported = textures->GetStagingBytes() > 0;

                const auto budget      = textures->GetGpuMemoryBudget();
                gResult.budgetReported = budget.budgetBytes > 0;

                // Threshold 0 is always reached: the callback fires on the
                // first poll and not again while the pressure stays high.
                int fired = 0;
                textures->SetMemoryPressureCallback(
                    [&fired](const fra::GpuMemoryBudget&) { ++fired; }, 0.0);
                textures->PollMemoryPressure();
                textures->PollMemoryPressure();
                gResult.pressureEdgeOnce = fired == 1;

                const std::vector<fra::Vertex>   vertices(3);
                const std::vector<std::uint32_t> indices { 0, 1, 2 };
                const auto mesh      = meshes->CreateMesh(vertices, indices);
                const auto meshStats = meshes->GetStats();
                gResult.meshCounted =
                    meshStats.live == meshBase.live + 1 &&
                    meshStats.gpuBytes >=
                        meshBase.gpuBytes + 3 * sizeof(fra::Vertex) +
                            3 * sizeof(std::uint32_t);
                meshes->Destroy(mesh);
                mDestroyed = mesh;
                mMeshes    = meshes;

                const auto material = fra::MaterialBuilder(materials).Build();
                gResult.materialCounted =
                    materials->GetStats().live == matBase.live + 1;
                materials->Destroy(material);

                const auto built =
                    fra::MaterialBuilder(materials)
                        .SetAlphaMode(fra::AlphaMode::Mask)
                        .SetAlphaCutoff(0.5f)
                        .SetDebugName("AssetStatsBuilder")
                        .Build();
                gResult.builderCounted =
                    materials->Contains(built) &&
                    materials->GetStats().live == matBase.live + 1;
                materials->Destroy(built);

                textures->Destroy(rgba);
                gResult.statsReturnToBase =
                    textures->GetStats().live == texBase.live &&
                    meshes->GetStats().live == meshBase.live &&
                    materials->GetStats().live == matBase.live;
            }
            catch (const std::exception& ex)
            {
                gResult.error = ex.what();
            }
            mDone = true;
        }

        void Update() override
        {
            // Frames let the device retire the destroyed mesh's slot.
            mRenderer->BeginFrame();
            mRenderer->EndFrame();
            if (++mFrames < 8 || !mDone || !mWindow)
                return;

            if (mMeshes)
            {
                const std::vector<fra::Vertex>   vertices(3);
                const std::vector<std::uint32_t> indices { 0, 1, 2 };
                const auto mesh = mMeshes->CreateMesh(vertices, indices);
                gResult.meshSlotReused =
                    mesh.Index() == mDestroyed.Index() && mesh != mDestroyed;
                mMeshes->Destroy(mesh);
            }
            mWindow->Close();
        }

      private:
        bool                    mDone   = false;
        int                     mFrames = 0;
        skr::Arc<fra::MeshPool> mMeshes;
        fra::MeshHandle         mDestroyed {};
    };
} // namespace

TEST(AssetStats, CountsBytesBudgetAndPressureEdges)
{
    gResult = {};

    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                            o.SetShaderRoot(FREYA_SHADER_ROOT);
                            FreyaGpuTests::ApplyTestUpscaler(o);
                            o.SetTitle("AssetStats")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false);
                        });
                    })
                .Build<AssetStatsApp>();

        app->Run();
    }
    catch (const std::exception& ex)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
        return;
    }

    if (!gResult.error.empty())
    {
        if (gResult.error.find("Vulkan") != std::string::npos)
        {
            GTEST_SKIP() << "Vulkan/Freya init failed: " << gResult.error;
            return;
        }
        FAIL() << gResult.error;
    }
    ASSERT_TRUE(gResult.ran);
    EXPECT_TRUE(gResult.textureCounted);
    EXPECT_TRUE(gResult.rgbaBytesCounted);
    EXPECT_TRUE(gResult.bc7ExactBytes);
    EXPECT_TRUE(gResult.stagingReported);
    EXPECT_TRUE(gResult.budgetReported);
    EXPECT_TRUE(gResult.meshCounted);
    EXPECT_TRUE(gResult.materialCounted);
    EXPECT_TRUE(gResult.builderCounted);
    EXPECT_TRUE(gResult.pressureEdgeOnce);
    EXPECT_TRUE(gResult.statsReturnToBase);
    EXPECT_TRUE(gResult.meshSlotReused);
}
