#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kWidth     = 320;
    constexpr std::uint32_t kHeight    = 200;
    constexpr unsigned      kWarmUp    = 4;
    constexpr unsigned      kMaxFrames = 60;

    struct CaptureState
    {
        std::string          error;
        bool                 acceptedWithoutTarget = true;
        unsigned             captures              = 0;
        fra::ViewportCapture image;
    };

    CaptureState* gState = nullptr;

    /// A red emitter that covers part of the upper half of the view.
    class CaptureApp final : public fra::AbstractApplication
    {
      public:
        explicit CaptureApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto root      = GetRootServiceProvider();
            const auto meshes    = root->GetService<fra::MeshPool>();
            const auto materials = root->GetService<fra::MaterialPool>();
            const auto textures  = root->GetService<fra::TexturePool>();

            const std::uint8_t white[4] = { 255, 255, 255, 255 };
            const auto         red =
                fra::MaterialBuilder(materials)
                    .SetAlbedoFactor({ 0.f, 0.f, 0.f, 1.f })
                    .SetEmissive(
                        textures->CreateTextureFromMemory(white, 1, 1, 4, 1))
                    .SetEmissiveFactor(fra::Vec3(1.0f, 0.0f, 0.0f))
                    .Build();

            const fra::Vec3 corners[4] = {
                { -2.f, 0.5f, 0.f },
                { 2.f, 0.5f, 0.f },
                { 2.f, 2.f, 0.f },
                { -2.f, 2.f, 0.f },
            };
            std::vector<fra::Vertex> vertices(4);
            for (int i = 0; i < 4; ++i)
            {
                vertices[i].position = corners[i];
                vertices[i].color    = fra::Vec3(1.0f);
                vertices[i].normal   = fra::Vec3(0.0f, 0.0f, 1.0f);
                vertices[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
            }
            fra::Scene::Instance quad {};
            quad.mesh = meshes->CreateMesh(
                vertices, { 0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2 });
            quad.material  = red;
            quad.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            quad.entityId  = 1;
            mScene.Add(quad);

            auto advanced                 = fra::Advanced(*mRenderer);
            gState->acceptedWithoutTarget = advanced.RequestViewportCapture();
            if (!advanced.SetViewportTarget(kWidth, kHeight))
                gState->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto advanced = fra::Advanced(*mRenderer);
            ++mFrames;
            if (advanced.TryConsumeViewportCapture(gState->image))
                ++gState->captures;
            // Two in a row: consuming one must allow the next.
            if (!gState->error.empty() || gState->captures == 2 ||
                mFrames > kMaxFrames)
            {
                mWindow->Close();
                return;
            }
            if (mFrames >= kWarmUp && !advanced.RequestViewportCapture())
                gState->error = "Capture request refused";

            mRenderer->UpdateCamera(fra::Vec3(0.0f, 0.0f, 5.0f),
                                    fra::Vec3(0.0f), fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

      private:
        fra::Scene mScene;
        unsigned   mFrames = 0;
    };

    /// Texels clearly more red than blue in rows [first, last).
    unsigned CountRed(const fra::ViewportCapture& image,
                      const std::uint32_t first, const std::uint32_t last)
    {
        unsigned count = 0;
        for (std::uint32_t y = first; y < last; ++y)
            for (std::uint32_t x = 0; x < image.width; ++x)
            {
                const auto* p =
                    &image.rgba[(std::size_t { y } * image.width + x) * 4];
                count += p[0] > p[2] + 80 ? 1u : 0u;
            }
        return count;
    }
} // namespace

TEST(ViewportCapture, ReturnsTheViewportUprightInRgba)
{
    CaptureState state;
    gState = &state;
    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::EngineOptionsBuilder& options) {
                                options.SetShaderRoot(FREYA_SHADER_ROOT);
                                options.SetTitle("Freya viewport capture")
                                    .SetWidth(256)
                                    .SetHeight(256)
                                    .SetVSync(false)
                                    .SetFullscreen(false)
                                    .SetIblIntensity(0.0f)
                                    .SetAmbient(fra::Vec3(0.0f), 0.0f);
                            });
                    })
                .Build<CaptureApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gState = nullptr;

    ASSERT_TRUE(state.error.empty()) << state.error;
    EXPECT_FALSE(state.acceptedWithoutTarget);
    ASSERT_EQ(state.captures, 2u);
    EXPECT_EQ(state.image.width, kWidth);
    EXPECT_EQ(state.image.height, kHeight);
    ASSERT_EQ(state.image.rgba.size(), std::size_t { kWidth } * kHeight * 4);
    EXPECT_EQ(state.image.rgba[3], 255);
    EXPECT_GT(CountRed(state.image, 0, kHeight / 2), 500u);
    EXPECT_EQ(CountRed(state.image, kHeight / 2 + 10, kHeight), 0u);
}
