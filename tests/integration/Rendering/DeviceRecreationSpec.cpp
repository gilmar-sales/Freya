#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    struct RecreationResult
    {
        bool                       ran         = false;
        int                        recreations = 0;
        std::vector<std::uint32_t> epochs;
        bool                       oldMeshStale            = false;
        bool                       oldTextureStale         = false;
        bool                       newMeshLive             = false;
        bool                       newTextureLive          = false;
        bool                       generationsAdvance      = false;
        int                        framesAfterLastRecreate = 0;
        std::string                error;
    };

    RecreationResult gResult;

    class RecreationApp final : public fra::AbstractApplication
    {
      public:
        explicit RecreationApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            gResult.ran = true;
            auto meshes = GetRootServiceProvider()->GetService<fra::MeshPool>();
            auto textures =
                GetRootServiceProvider()->GetService<fra::TexturePool>();
            const std::vector<fra::Vertex>   vertices(3);
            const std::vector<std::uint32_t> indices { 0, 1, 2 };
            mOldMesh = meshes->CreateMesh(vertices, indices);
            const std::vector<std::uint8_t> pixels(4 * 4 * 4, 0xFF);
            mOldTexture =
                textures->CreateTextureFromMemory(pixels.data(), 4, 4, 4);
        }

        void OnDeviceRecreated(const std::uint32_t epoch) override
        {
            ++gResult.recreations;
            gResult.epochs.push_back(epoch);
            gResult.framesAfterLastRecreate = 0;

            auto meshes = GetRootServiceProvider()->GetService<fra::MeshPool>();
            auto textures =
                GetRootServiceProvider()->GetService<fra::TexturePool>();
            gResult.oldMeshStale    = !meshes->Contains(mOldMesh);
            gResult.oldTextureStale = !textures->Contains(mOldTexture);

            const std::vector<fra::Vertex>   vertices(3);
            const std::vector<std::uint32_t> indices { 0, 1, 2 };
            mNewMesh = meshes->CreateMesh(vertices, indices);
            const std::vector<std::uint8_t> pixels(4 * 4 * 4, 0x80);
            mNewTexture =
                textures->CreateTextureFromMemory(pixels.data(), 4, 4, 4);
            gResult.newMeshLive    = meshes->Contains(mNewMesh);
            gResult.newTextureLive = textures->Contains(mNewTexture);
            gResult.generationsAdvance =
                mNewMesh.Generation() > mOldMesh.Generation() &&
                mNewTexture.Generation() > mOldTexture.Generation();
        }

        void Update() override
        {
            ++mFrame;
            if (gResult.recreations > 0)
                ++gResult.framesAfterLastRecreate;

            // Blank frame: exercises the renderer built on the current device.
            // Held in its own scope: a renderer still referenced when the
            // device is recreated keeps its swapchain on the window.
            {
                const auto renderer = GetRenderer(*mWindow);
                renderer->BeginFrame();
                renderer->EndFrame();
            }

            if (mFrame == 2)
                RecreateDevice();

            if (mFrame >= 8 && mWindow)
                mWindow->Close();
        }

      private:
        int                mFrame = 0;
        fra::MeshHandle    mOldMesh;
        fra::TextureHandle mOldTexture;
        fra::MeshHandle    mNewMesh;
        fra::TextureHandle mNewTexture;
    };
} // namespace

TEST(DeviceRecreation, ExplicitAndForcedLossRebuildTheDevice)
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
                            o.SetDebugForceDeviceLostFrame(5)
                                .SetTitle("DeviceRecreation")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false);
                        });
                    })
                .Build<RecreationApp>();

        app->Run();
    }
    catch (const std::exception& ex)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
        return;
    }

    if (!gResult.error.empty())
        FAIL() << gResult.error;
    ASSERT_TRUE(gResult.ran);
    ASSERT_EQ(gResult.recreations, 2) << "explicit call + forced loss";
    EXPECT_EQ(gResult.epochs, (std::vector<std::uint32_t> { 1u, 2u }));
    EXPECT_TRUE(gResult.oldMeshStale);
    EXPECT_TRUE(gResult.oldTextureStale);
    EXPECT_TRUE(gResult.newMeshLive);
    EXPECT_TRUE(gResult.newTextureLive);
    EXPECT_TRUE(gResult.generationsAdvance);
    EXPECT_GE(gResult.framesAfterLastRecreate, 2)
        << "rendering must continue after the last recreation";
}
