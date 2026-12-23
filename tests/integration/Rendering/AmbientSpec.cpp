#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kSize      = 64;
    constexpr unsigned      kChange    = 8;
    constexpr unsigned      kMaxFrames = 120;
    // More than the frames in flight, so every slot is seen.
    constexpr std::size_t kCaptures = 6;

    struct AmbientState
    {
        std::string      error;
        int              before = -1;
        std::vector<int> after;
    };

    AmbientState* gState = nullptr;

    /// A white quad lit only by ambient.
    class AmbientApp final : public fra::AbstractApplication
    {
      public:
        explicit AmbientApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto root      = GetRootServiceProvider();
            const auto meshes    = root->GetService<fra::MeshPool>();
            const auto materials = root->GetService<fra::MaterialPool>();

            const fra::Vec3 corners[4] = {
                { -9.f, -9.f, 0.f },
                { 9.f, -9.f, 0.f },
                { 9.f, 9.f, 0.f },
                { -9.f, 9.f, 0.f },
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
            quad.material  = fra::MaterialBuilder(materials)
                                 .SetAlbedoFactor({ 1.f, 1.f, 1.f, 1.f })
                                 .Build();
            quad.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            quad.entityId  = 1;
            mScene.Add(quad);

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kSize, kSize))
                gState->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto                 advanced = fra::Advanced(*mRenderer);
            fra::ViewportCapture image;
            if (advanced.TryConsumeViewportCapture(image))
            {
                const auto center =
                    (std::size_t { kSize / 2 } * image.width + kSize / 2) * 4;
                const int value = image.rgba[center];
                if (mAmbientFrame == 0)
                {
                    gState->before = value;
                    mRenderer->SetAmbient(fra::Vec3(1.0f), 1.0f);
                    mAmbientFrame = mFrames;
                }
                else
                    gState->after.push_back(value);
            }
            ++mFrames;
            if (!gState->error.empty() || gState->after.size() == kCaptures ||
                mFrames > kMaxFrames)
            {
                mWindow->Close();
                return;
            }
            if (mFrames >= kChange)
                (void) advanced.RequestViewportCapture();

            mRenderer->UpdateCamera(fra::Vec3(0.0f, 0.0f, 5.0f),
                                    fra::Vec3(0.0f), fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

      private:
        fra::Scene mScene;
        unsigned   mFrames       = 0;
        unsigned   mAmbientFrame = 0;
    };
} // namespace

// Camera uniforms are uploaded once per frame, to the current slot only: a
// single SetAmbient must still reach every later frame.
TEST(Ambient, OneCallAppliesToEveryLaterFrame)
{
    AmbientState state;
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
                                options.SetTitle("Freya ambient")
                                    .SetWidth(128)
                                    .SetHeight(128)
                                    .SetVSync(false)
                                    .SetFullscreen(false)
                                    .SetIblIntensity(0.0f)
                                    .SetAmbient(fra::Vec3(0.0f), 0.0f);
                            });
                    })
                .Build<AmbientApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gState = nullptr;

    ASSERT_TRUE(state.error.empty()) << state.error;
    ASSERT_EQ(state.after.size(), kCaptures);
    for (const int value : state.after)
        EXPECT_GT(value, state.before + 40);
}
