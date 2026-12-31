#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kSize      = 128;
    constexpr unsigned      kMaxFrames = 200;
    /// Frames for an edit to reach a capture.
    constexpr unsigned kSettle = 12;

    struct TerrainState
    {
        std::string          error;
        std::size_t          chunks = 0;
        std::size_t          pendingAfterOne = 0;
        std::size_t          pendingAfterAll = 0;
        fra::ViewportCapture painted;
        fra::ViewportCapture holed;
    };

    TerrainState* gTerrain = nullptr;

    /// A flat terrain seen from above: red on the left, green on the right,
    /// then with a hole in the middle.
    class TerrainApp final : public fra::AbstractApplication
    {
      public:
        explicit TerrainApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services),
            mData(
                { .resolution = 65, .chunkSize = 32, .width = 64, .depth = 64 })
        {
        }

        void StartUp() override
        {
            mTerrain = GetRootServiceProvider()
                           ->GetService<fra::TerrainPool>()
                           ->Create();
            if (!mTerrain)
            {
                gTerrain->error = "No terrain";
                return;
            }
            const fra::TerrainLayer layers[] = {
                { .tint = { 0.8f, 0.0f, 0.0f } },
                { .tint = { 0.0f, 0.8f, 0.0f } },
            };
            mTerrain->SetLayers(layers);
            mTerrain->SetAppearance({ .antiTiling = 0, .macroVariation = 0 });
            mData.Paint({ .center = { 32, 0 }, .radius = 80, .hardness = 1 }, 1,
                        0.0f);
            for (std::uint32_t z = 0; z < 65; ++z)
                for (std::uint32_t x = 33; x < 65; ++x)
                    mData.SetWeights(x, z, { 0, 255 });
            // One chunk first, then the rest.
            if (!mTerrain->Sync(mData, 1))
                gTerrain->error = "Partial sync failed";
            gTerrain->pendingAfterOne = mTerrain->PendingChunks();
            if (!mTerrain->Sync(mData))
                gTerrain->error = "Sync failed";
            gTerrain->pendingAfterAll = mTerrain->PendingChunks();
            gTerrain->chunks = mTerrain->ChunkCount();

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kSize, kSize))
                gTerrain->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto                 advanced = fra::Advanced(*mRenderer);
            fra::ViewportCapture image;
            const bool got = advanced.TryConsumeViewportCapture(image);
            ++mFrames;
            if (got && mFrames > mEdited + kSettle)
            {
                if (gTerrain->painted.rgba.empty())
                {
                    gTerrain->painted = std::move(image);
                    // Edit while frames are in flight.
                    mData.SetHoles({ .center = { 0, 0 }, .radius = 8 }, true);
                    mData.Raise({ .center = { 20, 20 }, .radius = 8 }, 4.0f);
                    if (!mTerrain->Sync(mData))
                        gTerrain->error = "Resync failed";
                    mEdited = mFrames;
                }
                else
                    gTerrain->holed = std::move(image);
            }
            if (!gTerrain->error.empty() || !gTerrain->holed.rgba.empty() ||
                mFrames > kMaxFrames)
            {
                mTerrain.reset();
                mWindow->Close();
                return;
            }
            (void) advanced.RequestViewportCapture();

            mRenderer->UpdateCamera(fra::Vec3(0.0f, 60.0f, 0.01f),
                                    fra::Vec3(0.0f), fra::Vec3(0, 0, -1));
            mRenderer->BeginFrame();
            std::vector<fra::SceneInstanceUpload> uploads;
            mTerrain->Append(uploads, {}, 7);
            mRenderer->BeginSceneInstances();
            mRenderer->UploadSceneInstances(uploads);
            mRenderer->EndSceneInstances();
            mRenderer->EndFrame([] {});
        }

      private:
        fra::TerrainData              mData;
        std::unique_ptr<fra::Terrain> mTerrain;
        unsigned                      mFrames = 0;
        unsigned                      mEdited = 0;
    };

    const std::uint8_t* Pixel(const fra::ViewportCapture& image,
                              const std::uint32_t x, const std::uint32_t y)
    {
        return &image.rgba[(std::size_t { y } * image.width + x) * 4];
    }
} // namespace

TEST(Terrain, DrawsPaintedLayersAndAppliesEdits)
{
    TerrainState state;
    gTerrain = &state;
    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::EngineOptionsBuilder& options) {
                                options.SetShaderRoot(FREYA_SHADER_ROOT);
                                options.SetTitle("Freya terrain")
                                    .SetWidth(256)
                                    .SetHeight(256)
                                    .SetVSync(false)
                                    .SetFullscreen(false)
                                    .SetIblIntensity(0.0f)
                                    .SetAmbient(fra::Vec3(1.0f), 1.0f);
                            });
                    })
                .Build<TerrainApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gTerrain = nullptr;

    ASSERT_TRUE(state.error.empty()) << state.error;
    EXPECT_EQ(state.chunks, 4u);
    EXPECT_EQ(state.pendingAfterOne, 3u);
    EXPECT_EQ(state.pendingAfterAll, 0u);
    ASSERT_FALSE(state.painted.rgba.empty());
    ASSERT_FALSE(state.holed.rgba.empty());

    const auto* left   = Pixel(state.painted, kSize / 4, kSize / 2);
    const auto* right  = Pixel(state.painted, 3 * kSize / 4, kSize / 2);
    const auto* middle = Pixel(state.painted, kSize / 2 - 4, kSize / 2);
    EXPECT_GT(left[0], left[1] + 40);
    EXPECT_GT(right[1], right[0] + 40);
    EXPECT_GT(middle[0], 40);

    // The clear colour shows through the hole.
    const auto* hole = Pixel(state.holed, kSize / 2 - 4, kSize / 2);
    EXPECT_LT(hole[0], 20);
    EXPECT_LT(hole[1], 20);
}
